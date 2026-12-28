#include "windows_native.h"

#ifdef Q_OS_WIN

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
// These need windows.h before them.
#include <mmsystem.h>
#include <shellapi.h>

#include <QElapsedTimer>
#include <QEventLoopLocker>
#include <QGuiApplication>
#include <QTimer>
#include <QWindow>
#include <QtEndian>
#include <algorithm>

namespace {

constexpr int WavHeader = 44; // what Sounds::wav() puts before the samples
constexpr UINT IconMessage = WM_APP + 1;

// Copies as much of the text as fits, never half a surrogate pair.
template <size_t Size> void copyText(wchar_t (&to)[Size], const QString &text) {
    qsizetype n = std::min<qsizetype>(text.size(), Size - 1);
    if (n > 0 && n < text.size() && text[n - 1].isHighSurrogate())
        --n;
    text.left(n).toWCharArray(to);
    to[n] = 0;
}

void bringForward() {
    for (QWindow *window : QGuiApplication::topLevelWindows()) {
        if (!window->isVisible() || window->transientParent())
            continue;
        if (window->windowStates() & Qt::WindowMinimized)
            window->setWindowStates(window->windowStates() & ~Qt::WindowMinimized);
        window->raise();
        window->requestActivate();
    }
}

LRESULT CALLBACK iconProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == IconMessage) {
        const UINT event = LOWORD(lParam);
        if (event == NIN_SELECT || event == NIN_KEYSELECT || event == NIN_BALLOONUSERCLICK)
            bringForward();
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

} // namespace

struct WindowsChime::Playing {
    QByteArray samples; // Windows reads these until the chime is over
    HWAVEOUT out = nullptr;
    WAVEHDR header{};
    QElapsedTimer since;
    qint64 giveUpMs = 0;
    QTimer poll;
    // Closing the window during a chime lets it finish before the app goes.
    QEventLoopLocker locker;

    ~Playing() {
        if (!out)
            return;
        waveOutReset(out);
        waveOutUnprepareHeader(out, &header, sizeof header);
        waveOutClose(out);
    }
};

WindowsChime::WindowsChime(std::function<void(bool)> finished) : m_finished(std::move(finished)) {}

WindowsChime::~WindowsChime() = default;

void WindowsChime::play(const QByteArray &wav) {
    m_playing.reset();
    auto playing = std::make_unique<Playing>();
    playing->samples = wav.mid(WavHeader);

    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = qFromLittleEndian<quint16>(wav.constData() + 22);
    format.nSamplesPerSec = qFromLittleEndian<quint32>(wav.constData() + 24);
    format.nAvgBytesPerSec = qFromLittleEndian<quint32>(wav.constData() + 28);
    format.nBlockAlign = qFromLittleEndian<quint16>(wav.constData() + 32);
    format.wBitsPerSample = qFromLittleEndian<quint16>(wav.constData() + 34);

    WAVEHDR &header = playing->header;
    header.lpData = playing->samples.data();
    header.dwBufferLength = DWORD(playing->samples.size());
    if (waveOutOpen(&playing->out, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
        playing->out = nullptr;
        m_finished(false);
        return;
    }
    if (waveOutPrepareHeader(playing->out, &header, sizeof header) != MMSYSERR_NOERROR
        || waveOutWrite(playing->out, &header, sizeof header) != MMSYSERR_NOERROR) {
        m_finished(false);
        return;
    }
    // An output that stops taking sound, say one unplugged partway, never
    // reports the chime done, so allow it its own length and a while more.
    playing->giveUpMs = qint64(header.dwBufferLength) * 1000 / format.nAvgBytesPerSec + 5000;
    playing->since.start();
    QObject::connect(&playing->poll, &QTimer::timeout, &playing->poll, [this] { check(); });
    playing->poll.start(50);
    m_playing = std::move(playing);
}

void WindowsChime::check() {
    const bool done = m_playing->header.dwFlags & WHDR_DONE;
    if (!done && m_playing->since.elapsed() < m_playing->giveUpMs)
        return;
    // This runs from the timer that goes with it, so let that return first.
    m_playing->poll.stop();
    QTimer::singleShot(0, &m_playing->poll, [this, done] {
        const auto finished = std::move(m_playing);
        m_finished(done);
    });
}

struct WindowsNotifier::Icon {
    HWND window = nullptr;
    HICON image = nullptr;
    bool added = false;

    NOTIFYICONDATAW data() const {
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof data;
        data.hWnd = window;
        data.uID = 1;
        return data;
    }
};

WindowsNotifier::WindowsNotifier() : m_icon(std::make_unique<Icon>()) {
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = iconProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = L"PomoNotifier";
    RegisterClassW(&windowClass); // fails harmlessly when already registered
    // Never shown: it only hears about clicks on the icon.
    m_icon->window = CreateWindowExW(0, windowClass.lpszClassName, L"Pomo", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                     instance, nullptr);
    m_icon->image = static_cast<HICON>(LoadImageW(instance, L"IDI_ICON1", IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                                  GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
}

WindowsNotifier::~WindowsNotifier() {
    if (m_icon->added) {
        NOTIFYICONDATAW data = m_icon->data();
        Shell_NotifyIconW(NIM_DELETE, &data);
    }
    if (m_icon->window)
        DestroyWindow(m_icon->window);
    if (m_icon->image)
        DestroyIcon(m_icon->image);
}

bool WindowsNotifier::show(const QString &title, const QString &body) {
    if (!m_icon->window)
        return false;
    NOTIFYICONDATAW data = m_icon->data();
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP | NIF_INFO;
    data.uCallbackMessage = IconMessage;
    data.hIcon = m_icon->image ? m_icon->image : LoadIconW(nullptr, MAKEINTRESOURCEW(32512)) /* IDI_APPLICATION */;
    copyText(data.szTip, QStringLiteral("Pomo"));
    copyText(data.szInfoTitle, title);
    copyText(data.szInfo, body);
    // Pomo's own chime is the sound, and muting it means silence.
    data.dwInfoFlags = NIIF_NOSOUND;
    if (m_icon->added && Shell_NotifyIconW(NIM_MODIFY, &data))
        return true;
    // The first one, or the taskbar has restarted and forgotten the icon.
    m_icon->added = Shell_NotifyIconW(NIM_ADD, &data);
    if (m_icon->added) {
        data.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &data);
    }
    return m_icon->added;
}

#endif
