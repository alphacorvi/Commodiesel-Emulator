# Commodiesel Emulator

A standalone C++20 emulator of the Commodiesel virtual computer. Uses SDL3 for graphics, input and audio, and Luau for program execution.

## Build

Requires CMake 3.24+, a C++20 compiler and Git. CMake uses an installed SDL3 when available, otherwise downloads SDL3 3.4.14. Luau 0.747 is downloaded automatically. Internet access is needed for the first configure unless dependencies are already cached.

Run the commands from the repository root.

### Linux

Install the dependencies for your distribution:

**Arch Linux / Manjaro**

```sh
sudo pacman -S --needed base-devel cmake ninja git sdl3
```

**Ubuntu / Debian / Linux Mint**

```sh
sudo apt update
sudo apt install build-essential cmake ninja-build git pkg-config \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev \
  libxfixes-dev libxss-dev libxkbcommon-dev libwayland-dev \
  wayland-protocols libgl1-mesa-dev libegl1-mesa-dev \
  libasound2-dev libpulse-dev
```

On releases that provide `libsdl3-dev`, you can instead install that package alongside the basic build tools. Older distributions may require a newer CMake from [cmake.org](https://cmake.org/download/).

**Fedora**

```sh
sudo dnf install gcc gcc-c++ cmake ninja-build git SDL3-devel
```

**openSUSE Tumbleweed**

```sh
sudo zypper install gcc gcc-c++ cmake ninja git libSDL3-devel
```

Build and run on any of these distributions:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/commodiesel
```

If you prefer Make instead of Ninja, use a fresh build directory:

```sh
cmake -S . -B build-make -G "Unix Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build-make --parallel
./build-make/commodiesel
```

For distributions without an SDL3 development package, CMake can build SDL3 from source. See the [SDL Linux build dependencies](https://wiki.libsdl.org/SDL3/README-linux) for additional platform-specific packages.

### Windows (64-bit)

Install [Visual Studio 2022 Community or Build Tools](https://visualstudio.microsoft.com/downloads/) with **Desktop development with C++**, including the MSVC toolset, Windows SDK and CMake tools. Also install [Git for Windows](https://git-scm.com/download/win).

Open a Developer Command Prompt for VS 2022 in the repository root:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
build\Release\commodiesel.exe
```

Alternatively, with Ninja installed, use the **x64 Native Tools Command Prompt for VS 2022**:

```bat
cmake -S . -B build-ninja -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-ninja --parallel
build-ninja\commodiesel.exe
```

The build copies the bundled SDL3 runtime DLL next to the executable. Keep that DLL with the executable. Launch from the repository root so the bundled `fs/` directory is available.

These are source-build instructions. Prebuilt installers are not provided. The Windows build and additional Linux distributions have not yet been verified end to end.

## Usage

Type `help` for shell commands. Try `run pong.lua`, `run demo.lua`, `run music.lua` or `repl`.

Create programs with `make game.lua`, edit them with `edit game.lua`, and execute them with `run game.lua`. Drag across terminal output or the command input to select text, then press Ctrl+C to copy. Ctrl+Shift+C copies scrollback if nothing is selected. Ctrl+V pastes into the command line without executing it; use Enter to submit. Ctrl+A selects the command or, if empty, the scrollback. Ctrl+C with no selection, Escape or F10 stops a running program. Escape closes the emulator when the shell is idle. In the file editor, Escape opens the exit menu with Exit and Save & Quit; Escape again cancels the menu. The editor supports multiline paste, copy and cut. F11 toggles fullscreen.

Guest files are stored in `fs/`. Keep your own files and `.shellrc` when updating.

## Configuration

Use `turbo 60` in the shell to change CPU speed (supported range: 1–600). Optional settings in `fs/.shellrc`:

```text
set RESOLUTION 100x82
set VRAM 16
```

Resolution sets the graphics framebuffer size; VRAM is in KiB. Restart after changing these settings. CPU scheduling, including native callbacks, is handled automatically.

## API

See [SKILL.md](SKILL.md) for programming documentation. The emulator supports the shell, editor, graphics, textures, sprites, audio synthesis, input, local files and task scheduling. Some Roblox-specific APIs and exact rendering and timing behavior remain incomplete.
