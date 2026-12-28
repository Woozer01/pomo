#pragma once

#include <QtGlobal>

#ifdef Q_OS_WIN

#include <QByteArray>
#include <QString>
#include <functional>
#include <memory>

// What pw-play and notify-send do on Linux, done with Windows' own calls, so
// Pomo needs nothing else installed there.

// Plays one chime at a time on the default sound output.
class WindowsChime {
public:
    // `finished` hears whether each chime played to its end; one cut off by
    // the next, or by the app quitting, says nothing.
    explicit WindowsChime(std::function<void(bool played)> finished);
    ~WindowsChime();

    // Takes a WAV as Sounds::wav() makes it.
    void play(const QByteArray &wav);

private:
    struct Playing;
    void check();

    std::function<void(bool)> m_finished;
    std::unique_ptr<Playing> m_playing;
};

// Shows notifications from an icon beside the clock, which Windows requires.
// The icon comes with the first notification and stays until Pomo quits, so
// the notification stays in the notification center too. Clicking either
// brings the window forward.
class WindowsNotifier {
public:
    WindowsNotifier();
    ~WindowsNotifier();

    // False when Windows wouldn't take it. Do Not Disturb doesn't count:
    // Windows takes the notification and says nothing.
    bool show(const QString &title, const QString &body);

private:
    struct Icon;
    std::unique_ptr<Icon> m_icon;
};

#endif
