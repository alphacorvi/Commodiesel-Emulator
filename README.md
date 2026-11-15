# Commodiesel Emulator

A Commodiesel-style emulator built in C++20 with SDL3 and the Luau scripting VM. This repository packages the supplied emulator source, including the latest centered-display fix, into a standard GitHub project layout.

> **Source project:** This repository does not contain a precompiled `commodiesel.exe`. Building it requires a C++ toolchain, CMake, Git, and an internet connection for the first dependency download. GitHub Actions is configured to attempt a Windows build on each push and offer a downloadable artifact when successful.

## Latest update: centered display and resolution-aware window sizing

The included `src/main.cpp` and `src/bindings.cpp` contain the **Commodiesel 75 centered-display fix** supplied in the latest update:

- At resolutions up to `100x82`, the window uses the configured logical size at the chosen scale (for example, `100x40` at scale 8 displays in an `800x320` window).
- Larger framebuffers (such as `256x240`) retain the compact `800x656` window dimensions at scale 8.
- Sprite drawing is clipped to the centered framebuffer, so sprites outside the play area do not bleed into the black margins.
- Window resizing is consistent when scaling and resetting a script.
- The existing FPS formula, fullspeed scheduling, and VRAM configuration are unchanged.

**To try the 100x40 layout**, edit `fs/.shellrc` to `set RESOLUTION 100x40` before launching the emulator. The default remains `100x82` to preserve existing behavior. Games with hardcoded sprite coordinates still need to lay themselves out for a 40-pixel-tall display.

## Features in the supplied source

- Luau scripts loaded from the `fs/` directory and run with `run filename.lua`.
- SDL3 rendering and audio with 256-colour palette support.
- Configurable framebuffer size, optional unlimited VRAM, and function-speed mode through `fs/.shellrc`.
- CPU cycle instrumentation and basic terminal shell commands.
- Script/CPU scheduler at 60 Hz; **display FPS** capped independently by `60 / ceil((width * height) / 2048)`.

## Quick start for Windows (build from source)

1. Install **Visual Studio 2022 Community** or **Build Tools for Visual Studio 2022**, selecting **Desktop development with C++**.
2. Install [CMake](https://cmake.org/download/) and [Git](https://git-scm.com/downloads/win), making sure they are available in PATH.
3. Download or clone this repository, then double-click **`build-windows.bat`**.
4. When the build succeeds, double-click **`run-windows.bat`** to launch the emulator.
5. At the emulator's prompt, type `help`, or `run demo.lua` for the included basic example.

The first build downloads SDL3 and Luau source from their official repositories. This can require internet access and several minutes. The `runtime/windows/SDL3.dll` file supplied with the project is **not** an SDL3 development kit and cannot replace the build dependencies.

### Manual Windows build

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
.\run-windows.bat
```

### Linux or macOS build

A suitable C/C++ compiler, CMake 3.24+, Git, and any SDL3 system libraries needed for your OS are required. CMake will attempt to fetch SDL3 and Luau automatically when not already installed.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/commodiesel
```

Linux/macOS builds have **not** been checked in this packaged copy.

## Using the emulator

The shell expects programs under `fs/`. There is a minimal `fs/demo.lua` file for checking that Lua code can execute. Run from the repository directory (the helper batch file does this for you), and use:

```text
help
list
run demo.lua
turbo 60
scale 2
fullscreen toggle
stop
quit
```

Edit `fs/.shellrc` before launching to choose the frame resolution, fullspeed function execution, and VRAM capacity:

```text
set RESOLUTION 100x82
set FULLSPEED off
set VRAM 16KB
```

You can also use `set VRAM inf`. `FULLSPEED` changes **function-speed limits**, not the resolution-based display FPS cap. The framebuffer and script scheduler use different timing rules.

The exact supported emulator scripting API lives in `src/bindings.cpp` and `src/bindings.hpp`. The included example only prints text and is not a full game.

## Windows builds available from GitHub

On the repository page, open **Actions** → **Build Windows** → select a successful run → download **`Commodiesel-Windows-x64`** under **Artifacts**. Extract the downloaded artifact ZIP before running `commodiesel.exe`. This is intended as a convenient build for people who do not have Visual Studio installed. **The automatic workflow has not been tested against GitHub's build runners as part of preparing this archive**, so watch for a green checkmark before telling users the binary is available.

To publish a stable download link for everyone, upload a successful Windows build ZIP to the repository's **Releases** page.

## Repository structure

```text
src/                   Original C++ source, renamed to expected filenames
fs/                    Example script and emulator configuration
runtime/windows/       Uploaded SDL3.dll (x64), retained as a reference runtime
.github/workflows/     Automated Windows build
CMakeLists.txt          CMake project, fetches SDL3/Luau dependencies
build-windows.bat       Windows double-click build helper
run-windows.bat         Launch from the repo root after building
GITHUB_UPLOAD_GUIDE.txt  No-Git-command publishing instructions
```

## Dependencies and licensing

- [SDL3](https://github.com/libsdl-org/SDL) — zlib license.
- [Luau](https://github.com/luau-lang/luau) — MIT license.
- See `THIRD_PARTY.md` for details.

**The author has not supplied a license for this project's own source code.** To grant the public permission to modify or redistribute it, the owner should select and add a license before publishing. A common permissive choice is [MIT](https://choosealicense.com/licenses/mit/). Do not license code you do not have the rights to distribute.

## Status

Packaging has been checked for source filenames, expected folder layout, inclusion of all provided C++ source files, and ZIP integrity. A full SDL3/Luau compilation could not be performed in the packaging environment, so builds and runtime behavior are **not verified**.
