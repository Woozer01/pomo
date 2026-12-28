# Pomo

![Pomo counting down a focus period](docs/screenshot.png)

A Pomodoro timer for [Omarchy](https://omarchy.org): focus, take a short break, and after every fourth focus period take a long one. The ring drains as the time runs down, the dots show how far through the round of four you are, and a chime and a desktop notification say when each period is over: a soft ding when focus ends, a kitchen-timer ring when a break does. Pomo makes both sounds itself, so they need no sound theme.

Pomo follows the Omarchy theme and language live. It also has its own themes: **Omarchy** (the default, which takes the desktop theme's colors), **Tomato**, **Forest**, **Ocean**, **Dusk**, and the light **Paper**. Each gives focus, short breaks and long breaks their own color. Pick one with `T` or by clicking a swatch in the bottom corner. Pomo remembers your theme and timings.

## Shortcuts

| Key | Action |
| --- | --- |
| `Space` | Start or pause |
| `R` | Reset this period |
| `S` | Skip to the next period (a skipped focus period doesn't count) |
| `1` `2` `3` | Focus, short break, long break |
| `↑` `↓` (or `+` `-`) | A minute longer or shorter (1–99 minutes) |
| `P` | Switch between the usual timings: 25/5/15, 50/10/30, 90/20/30 |
| `C` | Hear the chime this period will end with |
| `M` | Mute or unmute the chime (or click the speaker) |
| `V` / `Shift+V` | Chime louder or softer: 25%, 50%, 75%, 100%, 150% (or scroll over the speaker) |
| `T` / `Shift+T` | Next or previous theme |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo or redo a reset, skip, or change of timing |
| `?` | Show or hide the shortcuts |
| `Q` | Quit (asks first if a period is under way) |

## Build

```sh
bin/build                              # into build/
bin/test                               # builds, then runs the tests offscreen
cmake --install build --prefix ~/.local  # puts Pomo in the app launcher
```

It needs `cmake`, a C++ compiler, and Qt 6 (base, declarative, svg, wayland). Notifications go through `notify-send` from `libnotify`, and the chime plays through `pw-play` (or `paplay`). If either is missing, Pomo says so in the window.

Settings live in `~/.config/pomo/pomo.conf`.

### Windows

With Visual Studio's C++ tools, CMake, and Qt 6.8 or later for MSVC (its default modules), in PowerShell:

```powershell
cmake -S . -B build -A x64 -DCMAKE_PREFIX_PATH=C:\Qt\6.8.3\msvc2022_64
cmake --build build --config Release
cd build; cpack -C Release              # zips Pomo with everything it needs
```

Unpack the zip anywhere and run `pomo.exe`; there is no installer. The chime and notifications go through Windows itself, so nothing else is needed. The Omarchy theme shows its default colors there, and the text is in English.

Settings live in `%LOCALAPPDATA%\pomo\pomo.conf`.

## License

MIT
