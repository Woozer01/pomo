#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSettings>
#include <QDate>
#include <cmath>
#include <memory>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "skin.h"
#include "sounds.h"
#include "theme.h"
#include "translator.h"

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#endif

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A stand-in for another program: a shell script, or on Windows a copy of
// fake_program.cpp's, which does what the script of the same name does.
QString fakeProgram(const QString &path, const QByteArray &script) {
#ifdef Q_OS_WIN
    Q_UNUSED(script)
    const QString program = path + ".exe";
    if (!QFile::exists(program))
        QFile::copy(FAKE_PROGRAM, program);
    return program;
#else
    write(path, script);
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return path;
#endif
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    return fakeProgram(directory + "/hyprctl", "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

// A notify-send that writes its arguments, one call per line, to calls.log.
QString fakeNotifier(const QString &directory) {
    return fakeProgram(directory + "/notify-send", "#!/bin/bash\necho \"$*\" >> '" + directory.toUtf8() + "/calls.log'\n");
}

// A sound player that keeps what it's sent on standard input as sound1.wav,
// sound2.wav and so on, and exits with the code in player-exit when there is
// one.
QString fakePlayer(const QString &directory) {
    const QByteArray d = directory.toUtf8();
    // Written under another name and renamed once whole, so a test never
    // reads half a sound.
    return fakeProgram(directory + "/pw-play", "#!/bin/bash\n[ \"$1\" = - ] || exit 2\ncat > '" + d + "/.playing'$$\nn=$(ls '" + d
                       + "' | grep -c '^sound')\nmv '" + d + "/.playing'$$ '" + d + "/sound'$((n + 1))'.wav'\nexit $(cat '"
                       + d + "/player-exit' 2>/dev/null || echo 0)\n");
}

// Never the real speakers: a backend under test plays into files.
void quiet(Backend &backend, const QString &directory) { backend.setSoundPlayer(fakePlayer(directory)); }

// What the fake player has played so far, as "ding" and "ring", with the
// volume after an @ when it isn't 100%: "ding@50".
QStringList played(const QString &directory) {
    QStringList sounds;
    for (int i = 1;; ++i) {
        QFile file(directory + QString("/sound%1.wav").arg(i));
        if (!file.open(QIODevice::ReadOnly))
            return sounds;
        const QByteArray bytes = file.readAll();
        QString name = "unknown";
        for (const int volume : Backend::volumes())
            for (const auto &[kind, label] : {std::pair{Sounds::Ding, "ding"}, std::pair{Sounds::Ring, "ring"}})
                if (bytes == Sounds::wav(kind, volume / 100.0))
                    name = volume == 100 ? QString(label) : QString("%1@%2").arg(label).arg(volume);
        sounds << name;
    }
}

QString readAll(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

// WCAG contrast ratio between two colors.
double contrast(const QColor &a, const QColor &b) {
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    auto lum = [&](const QColor &c) {
        return .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
    };
    const double x = lum(a), y = lum(b);
    return (std::max(x, y) + .05) / (std::min(x, y) + .05);
}

// A Backend on a temp settings file, a fake notify-send, and a clock the test
// moves by hand.
struct Rig {
    QTemporaryDir dir;
    qint64 now = 1'000'000;
    std::unique_ptr<Backend> backend;

    Rig() { open(); }
    void open() {
        backend = std::make_unique<Backend>(settings(), fakeNotifier(dir.path()));
        backend->setClock([this] { return now; });
        quiet(*backend, dir.path());
    }
    QString settings() const { return dir.filePath("pomo.conf"); }
    QString calls() const { return readAll(dir.filePath("calls.log")); }
    QStringList sounds() const { return played(dir.path()); }
    // Moves the clock on and lets the backend see it.
    void pass(qint64 ms) {
        now += ms;
        backend->checkClock();
    }
    // Runs the current period to its end.
    void finish() {
        if (!backend->running())
            backend->toggle();
        pass(qint64(backend->remainingSeconds()) * 1000);
    }
};

} // namespace

class PomoTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void startsWithAFullFocusPeriod() {
        Rig rig;
        Backend &b = *rig.backend;
        QCOMPARE(b.phase(), int(Backend::Focus));
        QCOMPARE(b.remainingSeconds(), 25 * 60);
        QCOMPARE(b.lengthMinutes(), 25);
        QVERIFY(!b.running());
        QVERIFY(!b.started());
        QCOMPARE(b.progress(), 0.0);
    }

    void countsDownAndPauses() {
        Rig rig;
        Backend &b = *rig.backend;
        b.toggle();
        QVERIFY(b.running());
        QVERIFY(b.started());
        rig.pass(5000);
        QCOMPARE(b.remainingSeconds(), 25 * 60 - 5);
        // A part-second still showing counts as the whole second.
        rig.pass(300);
        QCOMPARE(b.remainingSeconds(), 25 * 60 - 5);
        b.toggle();
        QVERIFY(!b.running());
        rig.pass(60'000);
        QCOMPARE(b.remainingSeconds(), 25 * 60 - 5);
        QVERIFY(b.started());
    }

    void pausedAtOnceIsStillStarted() {
        // Start and pause in the same instant, before the clock moves.
        Rig rig;
        rig.backend->toggle();
        rig.backend->toggle();
        QVERIFY(rig.backend->started());
        rig.backend->reset();
        QVERIFY(!rig.backend->started());
        rig.backend->undo();
        QVERIFY(rig.backend->started());
        rig.backend->skip();
        QVERIFY(!rig.backend->started());
    }

    void focusEndsInAShortBreakAndSaysSo() {
        Rig rig;
        Backend &b = *rig.backend;
        QSignalSpy finished(&b, &Backend::finished);
        rig.finish();
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toInt(), int(Backend::Focus));
        QCOMPARE(b.phase(), int(Backend::ShortBreak));
        QVERIFY(!b.running());
        QCOMPARE(b.remainingSeconds(), 5 * 60);
        QCOMPARE(b.todayCount(), 1);
        QCOMPARE(b.cycleCount(), 1);
        QVERIFY(!b.notifierMissing());
        QTRY_VERIFY(rig.calls().contains("Focus period done Time for a short break."));

        rig.finish();
        QCOMPARE(b.phase(), int(Backend::Focus));
        QTRY_VERIFY(rig.calls().contains("Break over Time to focus."));
        QCOMPARE(b.todayCount(), 1);
    }

    void endingsChimeEachTheirOwnWay() {
        Rig rig;
        Backend &b = *rig.backend;
        QVERIFY(b.soundOn());
        rig.finish();
        QTRY_COMPARE(rig.sounds(), QStringList{"ding"});
        rig.finish();
        QTRY_COMPARE(rig.sounds(), (QStringList{"ding", "ring"}));
        QVERIFY(b.soundProblem().isEmpty());
        // C plays what this period will end with: the ding for focus, the
        // ring for a break.
        b.previewChime();
        QTRY_COMPARE(rig.sounds(), (QStringList{"ding", "ring", "ding"}));
        b.skip();
        b.previewChime();
        QTRY_COMPARE(rig.sounds(), (QStringList{"ding", "ring", "ding", "ring"}));
    }

    void muteIsRememberedAndUnmutingPlaysTheChime() {
        Rig rig;
        rig.backend->toggleSound();
        QVERIFY(!rig.backend->soundOn());
        rig.finish();
        rig.backend->previewChime();
        QTest::qWait(300);
        QVERIFY(rig.sounds().isEmpty());

        rig.open();
        QVERIFY(!rig.backend->soundOn());
        rig.backend->toggleSound();
        QVERIFY(rig.backend->soundOn());
        QTRY_COMPARE(rig.sounds(), QStringList{"ding"});
        rig.open();
        QVERIFY(rig.backend->soundOn());
    }

    void volumeStepsAndIsRemembered() {
        Rig rig;
        Backend &b = *rig.backend;
        // A step at a time, each heard out: a new chime cuts off one still
        // playing.
        auto step = [&](int by) -> QString {
            const qsizetype before = rig.sounds().size();
            b.changeVolume(by);
            if (!QTest::qWaitFor([&] { return rig.sounds().size() > before; }))
                return "nothing played";
            return rig.sounds().last();
        };
        QCOMPARE(b.volume(), 100);
        // Each step plays the ding at the new level.
        QCOMPARE(step(-1), QString("ding@75"));
        QCOMPARE(step(-1), QString("ding@50"));
        QCOMPARE(step(-1), QString("ding@25"));
        // At the end of the range it stays, and plays again so the key answers.
        QCOMPARE(step(-1), QString("ding@25"));
        QCOMPARE(b.volume(), 25);
        QCOMPARE(step(9), QString("ding@150"));
        QCOMPARE(b.volume(), 150);

        // A period's end plays at the chosen level too.
        rig.finish();
        QTRY_COMPARE(rig.sounds().size(), 6);
        QCOMPARE(rig.sounds().last(), QString("ding@150"));

        QCOMPARE(step(-2), QString("ding@75"));
        rig.open();
        QCOMPARE(rig.backend->volume(), 75);
    }

    void louderUnmutesAndSofterDoesNot() {
        Rig rig;
        Backend &b = *rig.backend;
        b.toggleSound();
        b.changeVolume(-1);
        QVERIFY(!b.soundOn());
        QCOMPARE(b.volume(), 75);
        QTest::qWait(200);
        QVERIFY(rig.sounds().isEmpty());
        b.changeVolume(1);
        QVERIFY(b.soundOn());
        QCOMPARE(b.volume(), 100);
        QTRY_COMPARE(rig.sounds(), QStringList{"ding"});
    }

    void aNewChimeCutsOffTheOneBefore() {
        // A player that takes its time, as a real one playing two seconds of
        // sound does.
        Rig rig;
        const QString slow = fakeProgram(rig.dir.filePath("slow-player"), "#!/bin/bash\ncat > /dev/null\nexec sleep 30\n");
        Backend &b = *rig.backend;
        b.setSoundPlayer(slow);
        b.previewChime();
        b.previewChime();
        b.previewChime();
        QTRY_COMPARE(b.findChildren<QProcess *>().size(), 1);
        // Cutting one off isn't a failure worth reporting.
        QVERIFY(b.soundProblem().isEmpty());
    }

    void aChimeThatCannotPlaySaysWhy() {
        Rig rig;
        Backend &b = *rig.backend;
        b.setSoundPlayer({});
        rig.finish();
        QCOMPARE(b.soundProblem(), QString("player"));

        quiet(b, rig.dir.path());
        QVERIFY(write(rig.dir.filePath("player-exit"), "1"));
        rig.finish();
        QTRY_COMPARE(b.soundProblem(), QString("failed"));

        QVERIFY(QFile::remove(rig.dir.filePath("player-exit")));
        rig.finish();
        QTRY_VERIFY(b.soundProblem().isEmpty());

        b.setSoundPlayer(rig.dir.filePath("no-such-player"));
        rig.finish();
        QTRY_COMPARE(b.soundProblem(), QString("player"));
        // Muting clears it; there's nothing left to fix.
        b.toggleSound();
        QVERIFY(b.soundProblem().isEmpty());
    }

    void chimesAreSoundsWorthHearing() {
        for (const Sounds::Kind kind : {Sounds::Ding, Sounds::Ring}) {
            const QVector<float> sound = Sounds::samples(kind);
            // About two seconds: long enough to notice, short enough not to nag.
            QVERIFY(sound.size() > 1.5 * Sounds::Rate && sound.size() < 3 * Sounds::Rate);
            float peak = 0;
            for (float s : sound) {
                QVERIFY(std::isfinite(s));
                peak = std::max(peak, std::abs(s));
            }
            // Soft: well below full scale, but still there to hear.
            QVERIFY(peak > 0.1f && peak <= 0.25f);
            // Starts and ends in silence, so neither end clicks, and comes up
            // gently rather than at full strength.
            QVERIFY(std::abs(sound.first()) < 0.01f);
            float opening = 0;
            for (int i = 0; i < Sounds::Rate / 100; ++i)
                opening = std::max(opening, std::abs(sound[i]));
            QVERIFY2(opening < peak / 2, "loud within its first 10 ms");
            QVERIFY(std::abs(sound.last()) < 0.001f);

            const QByteArray &wav = Sounds::wav(kind);
            QCOMPARE(wav.left(4), QByteArray("RIFF"));
            QCOMPARE(wav.mid(8, 8), QByteArray("WAVEfmt "));
            QCOMPARE(qFromLittleEndian<quint32>(wav.constData() + 24), quint32(Sounds::Rate));
            QCOMPARE(qFromLittleEndian<quint32>(wav.constData() + 40), quint32(sound.size() * 2));
            QCOMPARE(wav.size(), 44 + sound.size() * 2);
            // Louder and softer are the same sound, scaled.
            const QByteArray half = Sounds::wav(kind, 0.5);
            const qsizetype loudest = std::max_element(sound.begin(), sound.end(), [](float a, float b) {
                return std::abs(a) < std::abs(b);
            }) - sound.begin();
            const auto at = [](const QByteArray &w, qsizetype i) {
                return qFromLittleEndian<qint16>(w.constData() + 44 + i * 2);
            };
            QVERIFY(std::abs(at(half, loudest) * 2 - at(wav, loudest)) <= 2);
        }
        QVERIFY(Sounds::wav(Sounds::Ding) != Sounds::wav(Sounds::Ring));
    }

    void everyFourthFocusEarnsALongBreak() {
        Rig rig;
        Backend &b = *rig.backend;
        for (int i = 0; i < 3; ++i) {
            rig.finish();
            QCOMPARE(b.phase(), int(Backend::ShortBreak));
            b.skip();
        }
        rig.finish();
        QCOMPARE(b.phase(), int(Backend::LongBreak));
        QCOMPARE(b.cycleCount(), 4);
        QCOMPARE(b.todayCount(), 4);
        QCOMPARE(b.remainingSeconds(), 15 * 60);
        rig.finish();
        QCOMPARE(b.phase(), int(Backend::Focus));
        QCOMPARE(b.cycleCount(), 0);
    }

    void skippingFocusDoesNotCountIt() {
        Rig rig;
        Backend &b = *rig.backend;
        b.toggle();
        rig.pass(60'000);
        b.skip();
        QCOMPARE(b.phase(), int(Backend::ShortBreak));
        QVERIFY(!b.running());
        QCOMPARE(b.todayCount(), 0);
        QCOMPARE(b.cycleCount(), 0);
        QVERIFY(rig.calls().isEmpty());
    }

    void resetUndoesAndRedoes() {
        Rig rig;
        Backend &b = *rig.backend;
        QVERIFY(!b.canUndo());
        b.toggle();
        rig.pass(90'000);
        b.reset();
        QVERIFY(!b.running());
        QVERIFY(!b.started());
        QCOMPARE(b.remainingSeconds(), 25 * 60);
        QVERIFY(b.canUndo());

        b.undo();
        QCOMPARE(b.remainingSeconds(), 25 * 60 - 90);
        // Undo lands paused, so nothing counts down by surprise.
        QVERIFY(!b.running());
        QVERIFY(b.canRedo());
        b.redo();
        QCOMPARE(b.remainingSeconds(), 25 * 60);
        b.undo();
        b.selectPhase(Backend::LongBreak);
        QVERIFY(!b.canRedo());
        b.undo();
        QCOMPARE(b.phase(), int(Backend::Focus));
        QCOMPARE(b.remainingSeconds(), 25 * 60 - 90);
    }

    void aFreshPeriodIsNothingToReset() {
        Rig rig;
        rig.backend->reset();
        rig.backend->selectPhase(Backend::Focus);
        QVERIFY(!rig.backend->canUndo());
    }

    void lengthsChangeAndAreRemembered() {
        Rig rig;
        Backend &b = *rig.backend;
        b.adjustLength(1);
        QCOMPARE(b.lengthMinutes(), 26);
        QCOMPARE(b.remainingSeconds(), 26 * 60);
        b.selectPhase(Backend::ShortBreak);
        b.adjustLength(-10);
        QCOMPARE(b.lengthMinutes(), Backend::MinMinutes);
        b.undo();
        QCOMPARE(b.lengthMinutes(), 5);
        b.selectPhase(Backend::LongBreak);
        b.adjustLength(200);
        QCOMPARE(b.lengthMinutes(), Backend::MaxMinutes);

        rig.open();
        QCOMPARE(rig.backend->lengthMinutes(), 26);
        rig.backend->selectPhase(Backend::ShortBreak);
        QCOMPARE(rig.backend->lengthMinutes(), 5);
        rig.backend->selectPhase(Backend::LongBreak);
        QCOMPARE(rig.backend->lengthMinutes(), Backend::MaxMinutes);
    }

    void presetsSwitchEveryLengthAtOnce() {
        Rig rig;
        Backend &b = *rig.backend;
        b.cyclePreset();
        QCOMPARE(b.focusMinutes(), 50);
        QCOMPARE(b.shortMinutes(), 10);
        QCOMPARE(b.longMinutes(), 30);
        QCOMPARE(b.remainingSeconds(), 50 * 60);
        b.cyclePreset();
        QCOMPARE(b.focusMinutes(), 90);
        b.cyclePreset();
        QCOMPARE(b.focusMinutes(), 25);
        b.undo();
        QCOMPARE(b.focusMinutes(), 90);

        // Timings of the user's own go back to the first preset.
        b.adjustLength(-1);
        b.cyclePreset();
        QCOMPARE(b.focusMinutes(), 25);
        QCOMPARE(b.shortMinutes(), 5);

        // A period under way keeps the time it has had.
        b.toggle();
        rig.pass(60'000);
        b.cyclePreset();
        QCOMPARE(b.remainingSeconds(), 49 * 60);
        QVERIFY(b.running());
        rig.open();
        QCOMPARE(rig.backend->focusMinutes(), 50);
    }

    void aPeriodUnderWayKeepsItsElapsedTime() {
        Rig rig;
        Backend &b = *rig.backend;
        b.toggle();
        rig.pass(60'000);
        b.adjustLength(2);
        QCOMPARE(b.lengthMinutes(), 27);
        QCOMPARE(b.remainingSeconds(), 26 * 60);
        QVERIFY(b.running());
        // Shortening never ends the period outright.
        b.adjustLength(-24);
        QCOMPARE(b.lengthMinutes(), 3);
        QCOMPARE(b.remainingSeconds(), 2 * 60);
        b.adjustLength(-2);
        QCOMPARE(b.remainingSeconds(), 1);
        QVERIFY(b.running());
    }

    void theTallyStartsOverEachDay() {
        Rig rig;
        {
            QSettings settings(rig.settings(), QSettings::IniFormat);
            settings.setValue("today/date", QDate::currentDate().addDays(-1).toString(Qt::ISODate));
            settings.setValue("today/count", 7);
            settings.setValue("today/cycle", 3);
        }
        rig.open();
        QCOMPARE(rig.backend->todayCount(), 0);
        QCOMPARE(rig.backend->cycleCount(), 0);
        rig.finish();
        rig.open();
        QCOMPARE(rig.backend->todayCount(), 1);
        QCOMPARE(rig.backend->cycleCount(), 1);
    }

    void aMissingNotifierIsReported() {
        QTemporaryDir dir;
        Backend b(dir.filePath("pomo.conf"), dir.filePath("no-such-notify-send"));
        quiet(b, dir.path());
        b.setLengthSeconds(Backend::Focus, 1);
        QVERIFY(!b.notifierMissing());
        b.toggle();
        QTRY_VERIFY(b.notifierMissing());
        QCOMPARE(b.phase(), int(Backend::ShortBreak));
    }

    void theRealClockEndsAPeriod() {
        QTemporaryDir dir;
        Backend b(dir.filePath("pomo.conf"), fakeNotifier(dir.path()));
        quiet(b, dir.path());
        b.setLengthSeconds(Backend::Focus, 2);
        QSignalSpy remaining(&b, &Backend::remainingChanged);
        b.toggle();
        QTRY_COMPARE_WITH_TIMEOUT(b.phase(), int(Backend::ShortBreak), 4000);
        // It ticked once a second on the way.
        QVERIFY(remaining.size() >= 2);
    }

#ifdef Q_OS_WIN
    void windowsPlaysAndNotifiesItself() {
        // No stand-ins: Windows' own sound output and notifications. A machine
        // may lack either (a build server has no sound card), and then Pomo
        // has to say so.
        const bool hasOutput = waveOutGetNumDevs() > 0;
        const bool hasTaskbar = FindWindowW(L"Shell_TrayWnd", nullptr) != nullptr;
        qInfo() << "sound output:" << hasOutput << "taskbar:" << hasTaskbar;
        QTemporaryDir dir;
        Backend b(dir.filePath("pomo.conf"));
        QVERIFY(!b.notifierMissing());
        b.setLengthSeconds(Backend::Focus, 1);
        b.toggle();
        QTRY_COMPARE(b.phase(), int(Backend::ShortBreak));
        QCOMPARE(b.notifierMissing(), !hasTaskbar);
        // Longer than the chime, so one that fails partway shows too.
        QTest::qWait(3000);
        QCOMPARE(b.soundProblem(), hasOutput ? QString() : QString("failed"));
        // A chime cut off by the next, and one by the app going, are no trouble.
        b.previewChime();
        b.previewChime();
        QCOMPARE(b.soundProblem(), hasOutput ? QString() : QString("failed"));
    }
#endif

    void skinFollowsOmarchyByDefault() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "accent = \"#ff0000\"\nbackground = \"#101010\"\n"
                                                         "green = \"#00ff00\"\nblue = \"#0000ff\"\n"));
        Theme theme(dir.path());
        Skin skin(&theme, dir.filePath("pomo.conf"));
        QCOMPARE(skin.name(), QString("omarchy"));
        QCOMPARE(skin.focus(), QColor("#ff0000"));
        QCOMPARE(skin.shortBreak(), QColor("#00ff00"));
        QCOMPARE(skin.longBreak(), QColor("#0000ff"));
        QCOMPARE(skin.background(), QColor("#101010"));

        QSignalSpy changed(&skin, &Skin::changed);
        QVERIFY(write(dir.path() + "/theme/colors.toml", "accent = \"#123456\"\nbackground = \"#fafafa\"\n"));
        QTRY_COMPARE(skin.focus(), QColor("#123456"));
        QVERIFY(skin.light());
        QVERIFY(!changed.isEmpty());
    }

    void omarchySkinKeepsPeriodsApart() {
        // Some themes make their accent and blue the same color.
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "accent = \"#b59790\"\ngreen = \"#87a9b0\"\n"
                                                         "blue = \"#b59790\"\nmagenta = \"#c4d8e2\"\n"));
        Theme theme(dir.path());
        Skin skin(&theme, dir.filePath("pomo.conf"));
        QCOMPARE(skin.shortBreak(), QColor("#87a9b0"));
        QCOMPARE(skin.longBreak(), QColor("#c4d8e2"));
    }

    void skinCyclesAndIsRemembered() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        Skin skin(&theme, dir.filePath("pomo.conf"));
        QCOMPARE(skin.names().first(), QString("omarchy"));
        skin.cycle(1);
        QCOMPARE(skin.name(), skin.names().at(1));
        skin.cycle(-2);
        QCOMPARE(skin.name(), skin.names().last());
        QVERIFY(skin.light());

        Skin again(&theme, dir.filePath("pomo.conf"));
        QCOMPARE(again.name(), skin.names().last());
        again.select("no-such-theme");
        QCOMPARE(again.name(), skin.names().last());

        QSettings(dir.filePath("pomo.conf"), QSettings::IniFormat).setValue("skin", "gone");
        Skin fallback(&theme, dir.filePath("pomo.conf"));
        QCOMPARE(fallback.name(), QString("omarchy"));
    }

    void fixedSkinsRead() {
        // Text reads on every fixed palette, and each period's ring on its
        // background and track.
        QTemporaryDir dir;
        Theme theme(dir.path());
        Skin skin(&theme, dir.filePath("pomo.conf"));
        QStringList problems;
        for (const QString &name : skin.names().mid(1)) {
            const Skin::Palette p = skin.palette(name);
            if (contrast(p.foreground, p.background) < 7)
                problems << name + ": foreground";
            if (contrast(p.muted, p.background) < 3.5)
                problems << name + ": muted";
            for (const QColor &color : {p.focus, p.shortBreak, p.longBreak}) {
                if (contrast(color, p.background) < 3)
                    problems << name + ": " + color.name() + " on the background";
                if (contrast(color, Skin::readableOn(color)) < 4.5)
                    problems << name + ": a caption on " + color.name();
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
        QCOMPARE(Skin::readableOn(QColor("#ffd60a")), QColor("black"));
        QCOMPARE(Skin::readableOn(QColor("#3d5a80")), QColor("white"));
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        Skin skin(&theme, dir.filePath("pomo.conf"));
        Backend backend(dir.filePath("pomo.conf"), fakeNotifier(dir.path()));
        quiet(backend, dir.path());

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("skin", &skin);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto text = [&](const char *name) {
            auto *found = item(window->contentItem(), name);
            return found ? found->property("text").toString() : QString("<no %1>").arg(name);
        };
        QCOMPARE(text("time"), QString("25:00"));
        QCOMPARE(text("phaseLabel"), QString("Focus · 25 min"));
        QCOMPARE(text("toggleButton"), QString("Start"));
        QCOMPARE(text("today"), QString("0 focus periods today"));

        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(backend.running());
        QCOMPARE(text("toggleButton"), QString("Pause"));
        QCOMPARE(window->title(), QString("25:00 · Pomo"));
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!backend.running());
        QCOMPARE(text("toggleButton"), QString("Resume"));
        QCOMPARE(text("phaseLabel"), QString("Focus"));

        QTest::keyClick(window, Qt::Key_R);
        QCOMPARE(text("toggleButton"), QString("Start"));
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(text("toggleButton"), QString("Resume"));
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(text("toggleButton"), QString("Start"));

        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(text("time"), QString("26:00"));
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(text("time"), QString("24:00"));
        QTest::keyClick(window, Qt::Key_P);
        QCOMPARE(text("time"), QString("25:00"));
        QTRY_COMPARE(text("toast"), QString("Timings: 25 / 5 / 15 min"));
        QTest::keyClick(window, Qt::Key_P);
        QCOMPARE(text("time"), QString("50:00"));
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(text("time"), QString("24:00"));
        QTest::keyClick(window, Qt::Key_2);
        QCOMPARE(text("phaseLabel"), QString("Short break · 5 min"));
        QTest::keyClick(window, Qt::Key_S);
        QCOMPARE(backend.phase(), int(Backend::Focus));

        // The start button's caption reads on the period's color.
        auto *button = item(window->contentItem(), "toggleButton");
        QVERIFY(button);
        QCOMPARE(button->property("contentItem").value<QQuickItem *>()->property("color").value<QColor>(),
                 Skin::readableOn(skin.focus()));

        // Clicking a period's chip, and a theme's swatch.
        auto click = [&](const char *name) {
            auto *target = item(window->contentItem(), name);
            QVERIFY2(target, name);
            QTest::mouseClick(window, Qt::LeftButton, {},
                              target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint());
        };
        QTest::keyClick(window, Qt::Key_M);
        QVERIFY(!backend.soundOn());
        click("soundToggle");
        QVERIFY(backend.soundOn());
        QTRY_COMPARE(played(dir.path()), QStringList{"ding"});
        QTest::keyClick(window, Qt::Key_C);
        QTRY_COMPARE(played(dir.path()), (QStringList{"ding", "ding"}));
        QCOMPARE(text("volume"), QString("100%"));
        QTest::keyClick(window, Qt::Key_V, Qt::ShiftModifier);
        QCOMPARE(backend.volume(), 75);
        QCOMPARE(text("volume"), QString("75%"));
        QTRY_COMPARE(text("toast"), QString("Chime volume: 75%"));
        QTest::keyClick(window, Qt::Key_V);
        QCOMPARE(backend.volume(), 100);
        // Scrolling up over the speaker turns it up.
        auto *speakerItem = item(window->contentItem(), "soundToggle");
        QVERIFY(speakerItem);
        const QPoint middle = speakerItem->mapToScene(QPointF(speakerItem->width() / 2, speakerItem->height() / 2)).toPoint();
        QWheelEvent wheel(middle, window->mapToGlobal(middle), QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(window, &wheel);
        QCOMPARE(backend.volume(), 150);
        click("phase2");
        QCOMPARE(backend.phase(), int(Backend::LongBreak));
        click("swatch_ocean");
        QCOMPARE(skin.name(), QString("ocean"));
        QCOMPARE(window->color(), skin.background());
        QTest::keyClick(window, Qt::Key_T);
        QCOMPARE(skin.name(), QString("dusk"));
        QTest::keyClick(window, Qt::Key_T, Qt::ShiftModifier);
        QCOMPARE(skin.name(), QString("ocean"));
        QTRY_COMPARE(text("toast"), QString("Theme: Ocean"));

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // Keys belong to the overlay while it's up.
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!backend.running());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // Quitting partway through asks first, and Escape keeps going.
        QTest::keyClick(window, Qt::Key_Space);
        auto *confirm = window->findChild<QObject *>("confirmQuit");
        QTest::keyClick(window, Qt::Key_Q);
        QTRY_VERIFY(confirm->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!confirm->property("visible").toBool());
        QVERIFY(backend.running());
        // So does closing the window.
        QVERIFY(!window->close());
        QTRY_VERIFY(confirm->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!confirm->property("visible").toBool());
        QVERIFY(window->isVisible());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(PomoTests)
#include "pomo_tests.moc"
