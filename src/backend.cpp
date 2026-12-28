#include "backend.h"

#include "sounds.h"
#include "windows_native.h"

#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QEventLoopLocker>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <algorithm>

namespace {

const char *const lengthKeys[] = {"lengths/focus", "lengths/short", "lengths/long"};

QString defaultSettingsPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/pomo/pomo.conf";
}

QString today() { return QDate::currentDate().toString(Qt::ISODate); }

} // namespace

Backend::Backend(const QString &settingsPath, const QString &notifier, QObject *parent)
    : QObject(parent),
      m_settings(std::make_unique<QSettings>(settingsPath.isEmpty() ? defaultSettingsPath() : settingsPath,
                                             QSettings::IniFormat)),
      m_notifier(notifier.isEmpty() ? QStandardPaths::findExecutable("notify-send") : notifier),
      m_clock([] { return QDateTime::currentMSecsSinceEpoch(); }) {
    m_tick.setSingleShot(true);
    m_tick.setTimerType(Qt::PreciseTimer);
    connect(&m_tick, &QTimer::timeout, this, &Backend::tick);

    for (int phase = Focus; phase <= LongBreak; ++phase) {
        const int minutes = m_settings->value(lengthKeys[phase], m_lengths[phase] / 60).toInt();
        m_lengths[phase] = std::clamp(minutes, MinMinutes, MaxMinutes) * 60;
    }
    // The day's tally, and where in the cycle it is, start over each day.
    m_day = today();
    if (m_settings->value("today/date").toString() == m_day) {
        m_todayCount = m_settings->value("today/count").toInt();
        m_cycle = std::clamp(m_settings->value("today/cycle").toInt(), 0, cycleLength());
    }
    m_remainingMs = lengthMs();
    // Without notify-send nothing would say when time is up, so the window does.
    m_notifierMissing = m_notifier.isEmpty();
    m_soundOn = m_settings->value("sound", true).toBool();
    if (const qsizetype saved = volumes().indexOf(m_settings->value("volume", 100).toInt()); saved >= 0)
        m_volume = saved;
    m_player = QStandardPaths::findExecutable("pw-play");
    if (m_player.isEmpty())
        m_player = QStandardPaths::findExecutable("paplay");
#ifdef Q_OS_WIN
    m_windowsChime = std::make_unique<WindowsChime>(
        [this](bool played) { setSoundProblem(played ? QString() : QStringLiteral("failed")); });
    if (notifier.isEmpty()) {
        m_windowsNotifier = std::make_unique<WindowsNotifier>();
        m_notifierMissing = false;
    }
#endif
}

Backend::~Backend() {
    // A chime still playing as the app quits is cut short, quietly.
    for (QProcess *player : findChildren<QProcess *>()) {
        player->disconnect();
        player->kill();
        player->waitForFinished(500);
    }
}

qint64 Backend::remainingMs() const {
    return m_running ? std::max<qint64>(0, m_deadline - m_clock()) : m_remainingMs;
}

int Backend::remainingSeconds() const { return int((remainingMs() + 999) / 1000); }

double Backend::progress() const {
    return lengthMs() > 0 ? std::clamp(1.0 - double(remainingMs()) / double(lengthMs()), 0.0, 1.0) : 0.0;
}

void Backend::toggle() {
    if (m_running) {
        pause();
    } else {
        m_deadline = m_clock() + m_remainingMs;
        m_running = true;
        m_begun = true;
        scheduleTick();
    }
    emit stateChanged();
    emit remainingChanged();
}

void Backend::pause() {
    if (!m_running)
        return;
    m_remainingMs = remainingMs();
    m_running = false;
    m_tick.stop();
}

void Backend::reset() {
    if (!started())
        return;
    remember();
    pause();
    m_begun = false;
    m_remainingMs = lengthMs();
    emit stateChanged();
    emit remainingChanged();
}

void Backend::skip() {
    remember();
    if (m_phase == LongBreak)
        m_cycle = 0;
    enter(m_phase == Focus ? ShortBreak : Focus);
    save();
}

void Backend::selectPhase(int phase) {
    if (phase < Focus || phase > LongBreak || (phase == m_phase && !started()))
        return;
    remember();
    enter(phase);
}

void Backend::adjustLength(int minutes) {
    std::array<int, 3> lengths = m_lengths;
    lengths[m_phase] = std::clamp(m_lengths[m_phase] / 60 + minutes, MinMinutes, MaxMinutes) * 60;
    setLengths(lengths);
}

// The timings people use most, in the order P steps through them.
const QList<std::array<int, 3>> &Backend::presets() {
    static const QList<std::array<int, 3>> presets{{25, 5, 15}, {50, 10, 30}, {90, 20, 30}};
    return presets;
}

void Backend::cyclePreset() {
    std::array<int, 3> minutes{focusMinutes(), shortMinutes(), longMinutes()};
    const qsizetype at = presets().indexOf(minutes);
    minutes = presets().at(at < 0 ? 0 : (at + 1) % presets().size());
    setLengths({minutes[0] * 60, minutes[1] * 60, minutes[2] * 60});
}

void Backend::setLengths(const std::array<int, 3> &lengths) {
    if (lengths == m_lengths)
        return;
    remember();
    const qint64 delta = qint64(lengths[m_phase] - m_lengths[m_phase]) * 1000;
    const bool fresh = !started();
    m_lengths = lengths;
    // A period not yet begun takes the new length; one under way keeps the
    // time it has had, and what's left moves by the same amount.
    if (fresh) {
        m_remainingMs = lengthMs();
    } else if (m_running) {
        const qint64 now = m_clock();
        m_deadline = now + std::clamp(m_deadline - now + delta, qint64(1000), lengthMs());
        scheduleTick();
    } else {
        m_remainingMs = std::clamp(m_remainingMs + delta, qint64(1000), lengthMs());
    }
    save();
    emit stateChanged();
    emit remainingChanged();
}

void Backend::undo() {
    if (m_undo.isEmpty())
        return;
    m_redo.append(snapshot());
    restore(m_undo.takeLast());
}

void Backend::redo() {
    if (m_redo.isEmpty())
        return;
    m_undo.append(snapshot());
    restore(m_redo.takeLast());
}

void Backend::setLengthSeconds(int phase, int seconds) {
    const bool fresh = !started();
    m_lengths[phase] = seconds;
    if (phase == m_phase && fresh)
        m_remainingMs = lengthMs();
    emit stateChanged();
    emit remainingChanged();
}

Backend::Snapshot Backend::snapshot() const { return {m_phase, remainingMs(), m_cycle, m_lengths, started()}; }

// Undo and redo land paused, so nothing starts counting by surprise.
void Backend::restore(const Snapshot &snapshot) {
    pause();
    m_phase = snapshot.phase;
    m_remainingMs = snapshot.remainingMs;
    m_cycle = snapshot.cycle;
    m_lengths = snapshot.lengths;
    m_begun = snapshot.begun;
    save();
    emit historyChanged();
    emit stateChanged();
    emit remainingChanged();
}

void Backend::remember() {
    m_undo.append(snapshot());
    if (m_undo.size() > 100)
        m_undo.removeFirst();
    m_redo.clear();
    emit historyChanged();
}

void Backend::enter(int phase) {
    pause();
    m_begun = false;
    m_phase = phase;
    m_remainingMs = lengthMs();
    emit stateChanged();
    emit remainingChanged();
}

// Ticks land just after each whole second runs out, so the display turns
// over with the time rather than up to a second behind it.
void Backend::scheduleTick() {
    const qint64 left = remainingMs();
    const qint64 untilSecond = left % 1000 == 0 ? 1000 : left % 1000;
    m_tick.start(int(std::min(left, untilSecond)) + 5);
}

void Backend::tick() {
    if (!m_running)
        return;
    if (remainingMs() <= 0) {
        complete();
        return;
    }
    emit remainingChanged();
    scheduleTick();
}

void Backend::complete() {
    const int ended = m_phase;
    m_running = false;
    m_tick.stop();
    int next = Focus;
    if (ended == Focus) {
        // A window left open overnight starts the new day's tally here.
        if (m_day != today()) {
            m_day = today();
            m_todayCount = 0;
        }
        if (m_cycle >= cycleLength())
            m_cycle = 0;
        ++m_todayCount;
        ++m_cycle;
        next = m_cycle >= cycleLength() ? LongBreak : ShortBreak;
    } else if (ended == LongBreak) {
        m_cycle = 0;
    }
    // What came before a finished period is no longer worth going back to.
    m_undo.clear();
    m_redo.clear();
    emit historyChanged();
    enter(next);
    save();
    notify(ended);
    emit finished(ended);
}

void Backend::toggleSound() {
    m_soundOn = !m_soundOn;
    m_settings->setValue("sound", m_soundOn);
    if (!m_soundOn)
        m_soundProblem.clear();
    emit soundChanged();
    if (m_soundOn)
        chime(Focus);
}

const QList<int> &Backend::volumes() {
    static const QList<int> volumes{25, 50, 75, 100, 150};
    return volumes;
}

void Backend::changeVolume(int step) {
    const qsizetype level = std::clamp<qsizetype>(m_volume + step, 0, volumes().size() - 1);
    const bool unmute = step > 0 && !m_soundOn;
    if (level == m_volume && !unmute) {
        // Already as far as it goes: play it again, so the key still answers.
        chime(Focus);
        return;
    }
    m_volume = level;
    m_settings->setValue("volume", volume());
    if (unmute) {
        m_soundOn = true;
        m_settings->setValue("sound", true);
    }
    emit soundChanged();
    chime(Focus);
}

void Backend::previewChime() {
    if (m_soundOn)
        chime(m_phase);
}

// Focus ending and a break ending sound different, so you can tell which
// without looking: a soft ding for a break, a kitchen-timer ring to get
// back to work.
void Backend::chime(int ended) {
    if (!m_soundOn)
        return;
#ifdef Q_OS_WIN
    if (m_windowsChime) {
        m_windowsChime->play(Sounds::wav(ended == Focus ? Sounds::Ding : Sounds::Ring, volume() / 100.0));
        return;
    }
#endif
    if (m_player.isEmpty()) {
        setSoundProblem("player");
        return;
    }
    // One chime at a time: a new one, say from stepping the volume, cuts off
    // the one before rather than piling on top of it.
    for (QProcess *earlier : findChildren<QProcess *>()) {
        earlier->disconnect(this);
        connect(earlier, &QProcess::finished, earlier, &QObject::deleteLater);
        earlier->kill();
    }
    // The sound goes in on the player's standard input, so there is no file
    // to install or lose. Played alongside, never waited on; closing the
    // window during it lets it finish before the app goes.
    auto *player = new QProcess(this);
    auto locker = std::make_shared<QEventLoopLocker>();
    connect(player, &QProcess::finished, this, [this, player, locker](int code, QProcess::ExitStatus status) {
        setSoundProblem(code == 0 && status == QProcess::NormalExit ? QString() : QStringLiteral("failed"));
        player->deleteLater();
    });
    connect(player, &QProcess::errorOccurred, this, [this, player, locker](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        setSoundProblem("player");
        player->deleteLater();
    });
    // paplay reads standard input when given no file; pw-play wants "-".
    const bool paplay = QFileInfo(m_player).fileName() == QLatin1String("paplay");
    player->start(m_player, paplay ? QStringList() : QStringList{"-"});
    player->write(Sounds::wav(ended == Focus ? Sounds::Ding : Sounds::Ring, volume() / 100.0));
    player->closeWriteChannel();
}

void Backend::setSoundPlayer(const QString &player) {
    m_player = player;
#ifdef Q_OS_WIN
    m_windowsChime.reset();
#endif
}

void Backend::setSoundProblem(const QString &problem) {
    if (problem == m_soundProblem)
        return;
    m_soundProblem = problem;
    emit soundChanged();
}

void Backend::notify(int ended) {
    chime(ended);
    QString title, body;
    if (ended == Focus) {
        title = tr("Focus period done");
        body = m_phase == LongBreak ? tr("Time for a long break.") : tr("Time for a short break.");
    } else {
        title = tr("Break over");
        body = tr("Time to focus.");
    }
#ifdef Q_OS_WIN
    const bool sent = m_windowsNotifier ? m_windowsNotifier->show(title, body)
                                        : QProcess::startDetached(m_notifier, {"--app-name=Pomo", "--icon=pomo", title, body});
#else
    const bool sent = !m_notifier.isEmpty()
                   && QProcess::startDetached(m_notifier, {"--app-name=Pomo", "--icon=pomo", title, body});
#endif
    if (sent != !m_notifierMissing) {
        m_notifierMissing = !sent;
        emit notifierMissingChanged();
    }
}

void Backend::save() {
    for (int phase = Focus; phase <= LongBreak; ++phase)
        m_settings->setValue(lengthKeys[phase], m_lengths[phase] / 60);
    m_settings->setValue("today/date", m_day);
    m_settings->setValue("today/count", m_todayCount);
    m_settings->setValue("today/cycle", m_cycle);
}
