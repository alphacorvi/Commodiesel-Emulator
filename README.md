# Commodiesel Emulator

A standalone C++20 emulator of the Commodiesel virtual computer. Uses SDL3 for graphics, input and audio, and Luau for program execution.

## Build

Requires CMake 3.24+, a C++20 compiler, Git and Ninja. SDL3 and Luau dependencies are fetched automatically when needed.

Arch Linux:

```sh
sudo pacman -S --needed base-devel cmake ninja git sdl3
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/commodiesel
```

On Windows, run the CMake commands from a Visual Studio developer shell with Ninja installed, then launch `build/commodiesel.exe`.

## Usage

Type `help` for shell commands. Try `run pong.lua`, `run demo.lua`, `run music.lua` or `repl`.

Create programs with `make game.lua`, edit them with `edit game.lua`, and execute them with `run game.lua`. Ctrl+C or F10 stops the running program. F11 toggles fullscreen.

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
