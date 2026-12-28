#pragma once

#include <QList>
#include <QObject>
#include <QSettings>
#include <QTimer>
#include <array>
#include <functional>
#include <memory>

class WindowsChime;
class WindowsNotifier;

// The Pomodoro timer: a focus period, then a short break, and a long break
// after every fourth focus period. Time is measured against the wall clock,
// so a laptop that sleeps through a period still finds it over on waking.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(int phase READ phase NOTIFY stateChanged)
    Q_PROPERTY(bool running READ running NOTIFY stateChanged)
    Q_PROPERTY(bool started READ started NOTIFY stateChanged)
    Q_PROPERTY(int remainingSeconds READ remainingSeconds NOTIFY remainingChanged)
    Q_PROPERTY(double progress READ progress NOTIFY remainingChanged)
    Q_PROPERTY(int lengthMinutes READ lengthMinutes NOTIFY stateChanged)
    Q_PROPERTY(int focusMinutes READ focusMinutes NOTIFY stateChanged)
    Q_PROPERTY(int shortMinutes READ shortMinutes NOTIFY stateChanged)
    Q_PROPERTY(int longMinutes READ longMinutes NOTIFY stateChanged)
    Q_PROPERTY(int cycleCount READ cycleCount NOTIFY stateChanged)
    Q_PROPERTY(int cycleLength READ cycleLength CONSTANT)
    Q_PROPERTY(int todayCount READ todayCount NOTIFY stateChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(bool notifierMissing READ notifierMissing NOTIFY notifierMissingChanged)
    Q_PROPERTY(bool soundOn READ soundOn NOTIFY soundChanged)
    Q_PROPERTY(QString soundProblem READ soundProblem NOTIFY soundChanged)
    Q_PROPERTY(int volume READ volume NOTIFY soundChanged)

public:
    enum Phase { Focus = 0, ShortBreak = 1, LongBreak = 2 };
    Q_ENUM(Phase)

    static constexpr int MinMinutes = 1;
    static constexpr int MaxMinutes = 99;

    // Tests pass their own settings file and a fake notify-send.
    explicit Backend(const QString &settingsPath = {}, const QString &notifier = {}, QObject *parent = nullptr);
    ~Backend() override;

    int phase() const { return m_phase; }
    bool running() const { return m_running; }
    // Started once, even if paused again before any time has gone by.
    bool started() const { return m_running || m_begun || remainingMs() < lengthMs(); }
    int remainingSeconds() const;
    double progress() const;
    int lengthMinutes() const { return m_lengths[m_phase] / 60; }
    int focusMinutes() const { return m_lengths[Focus] / 60; }
    int shortMinutes() const { return m_lengths[ShortBreak] / 60; }
    int longMinutes() const { return m_lengths[LongBreak] / 60; }
    int cycleCount() const { return m_cycle; }
    int cycleLength() const { return 4; }
    int todayCount() const { return m_todayCount; }
    bool canUndo() const { return !m_undo.isEmpty(); }
    bool canRedo() const { return !m_redo.isEmpty(); }
    bool notifierMissing() const { return m_notifierMissing; }
    bool soundOn() const { return m_soundOn; }
    // Why the last chime didn't play: "player" (no pw-play or paplay) or
    // "failed" (the player, or Windows, gave up), or empty.
    QString soundProblem() const { return m_soundProblem; }
    // The chime's volume, as a percentage of its own soft level.
    int volume() const { return volumes().at(m_volume); }
    static const QList<int> &volumes();

    // Start, or pause where it is.
    Q_INVOKABLE void toggle();
    // Back to the start of this period.
    Q_INVOKABLE void reset();
    // On to the next period; a skipped focus period doesn't count.
    Q_INVOKABLE void skip();
    Q_INVOKABLE void selectPhase(int phase);
    // Lengthens or shortens this kind of period, by whole minutes.
    Q_INVOKABLE void adjustLength(int minutes);
    // Steps through the usual timings (25/5/15, 50/10/30, 90/20/30) for all
    // three kinds of period at once.
    Q_INVOKABLE void cyclePreset();
    static const QList<std::array<int, 3>> &presets();
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    // Mutes or unmutes the chime; unmuting plays it, so you hear what it is.
    Q_INVOKABLE void toggleSound();
    // One step louder or softer; louder unmutes. Plays the ding at the new
    // level, so you hear what you chose.
    Q_INVOKABLE void changeVolume(int step);
    // Plays the chime that will sound when this period ends.
    Q_INVOKABLE void previewChime();

    // For tests: a period's length in seconds, and the clock in use.
    void setLengthSeconds(int phase, int seconds);
    void setClock(std::function<qint64()> clock) { m_clock = std::move(clock); }
    // Reads the clock now rather than at the next tick.
    void checkClock() { tick(); }
    // For tests: the program that plays a WAV from its standard input, on
    // Windows too.
    void setSoundPlayer(const QString &player);

signals:
    void stateChanged();
    void remainingChanged();
    void historyChanged();
    void notifierMissingChanged();
    void soundChanged();
    // A period ran out; `phase` is the one that ended.
    void finished(int phase);

private:
    struct Snapshot {
        int phase;
        qint64 remainingMs;
        int cycle;
        std::array<int, 3> lengths;
        bool begun;
    };

    qint64 lengthMs() const { return qint64(m_lengths[m_phase]) * 1000; }
    qint64 remainingMs() const;
    Snapshot snapshot() const;
    void restore(const Snapshot &snapshot);
    void remember();
    void setLengths(const std::array<int, 3> &lengths);
    void enter(int phase);
    void pause();
    void scheduleTick();
    void tick();
    void complete();
    void notify(int ended);
    void chime(int ended);
    void setSoundProblem(const QString &problem);
    void save();

    std::unique_ptr<QSettings> m_settings;
    QString m_notifier;
    std::function<qint64()> m_clock;
    QTimer m_tick;

    int m_phase = Focus;
    bool m_running = false;
    bool m_begun = false; // this period has been started
    qint64 m_remainingMs = 0; // while paused
    qint64 m_deadline = 0;    // while running, on m_clock
    int m_cycle = 0;
    int m_todayCount = 0;
    QString m_day; // the day m_todayCount counts
    std::array<int, 3> m_lengths{25 * 60, 5 * 60, 15 * 60};
    QList<Snapshot> m_undo, m_redo;
    bool m_notifierMissing = false;
    QString m_player;
    bool m_soundOn = true;
    qsizetype m_volume = 3; // 100%
    QString m_soundProblem;
#ifdef Q_OS_WIN
    // Used unless a test names programs to run instead.
    std::unique_ptr<WindowsChime> m_windowsChime;
    std::unique_ptr<WindowsNotifier> m_windowsNotifier;
#endif
};
