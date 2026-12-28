// The Windows stand-in for the shell scripts in pomo_tests.cpp. Each copy goes
// by its own file name and works in its own folder, as the scripts do.
#include <windows.h>

#include <fcntl.h>
#include <io.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

int main(int argc, char *argv[]) {
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    wchar_t self[32768];
    GetModuleFileNameW(nullptr, self, 32768);
    const fs::path directory = fs::path(self).parent_path();
    const std::wstring name = fs::path(self).stem().wstring();
    auto input = [] { return std::string(std::istreambuf_iterator<char>(std::cin), {}); };

    if (name == L"notify-send") {
        std::string call;
        for (int i = 1; i < argc; ++i)
            call += (i > 1 ? " " : "") + std::string(argv[i]);
        std::ofstream(directory / "calls.log", std::ios::binary | std::ios::app) << call << '\n';
        return 0;
    }
    if (name == L"hyprctl") {
        std::ofstream(directory / "calls", std::ios::binary | std::ios::app) << '\n';
        std::cout << std::ifstream(directory / "response.json", std::ios::binary).rdbuf();
        return 0;
    }
    if (name == L"pw-play") {
        if (argc < 2 || std::string(argv[1]) != "-")
            return 2;
        const fs::path playing = directory / (".playing" + std::to_string(GetCurrentProcessId()));
        std::ofstream(playing, std::ios::binary) << input();
        int n = 1;
        for (const auto &entry : fs::directory_iterator(directory))
            n += entry.path().filename().wstring().rfind(L"sound", 0) == 0;
        fs::rename(playing, directory / ("sound" + std::to_string(n) + ".wav"));
        int code = 0;
        std::ifstream(directory / "player-exit") >> code;
        return code;
    }
    if (name == L"slow-player") {
        input();
        Sleep(30000);
        return 0;
    }
    return 3;
}
