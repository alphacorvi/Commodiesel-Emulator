# Commodiesel Emulator

A standalone C++20 / SDL3 emulator of the Commodiesel 75 virtual computer, using the Luau VM. Runs Commodiesel Lua programs locally, outside Roblox.

## Build

Requirements: CMake 3.24+, a C++20 compiler, Git, and optionally Ninja. CMake uses an installed SDL3 or fetches SDL 3.4.14, and fetches Luau 0.747. Initial configuration requires network access unless dependencies are already available. On Linux, install the SDL3 development package or the X11/Wayland and audio development dependencies for building SDL. On Arch Linux: `sudo pacman -S --needed base-devel cmake ninja git sdl3`.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/commodiesel
```

Windows: use the same commands from a Visual Studio developer shell with Ninja installed; launch `build/commodiesel.exe`. With a multi-config generator, use `cmake --build build --config Release` and launch `build/Release/commodiesel.exe`.

## Usage

Type `help` for available commands. Try `run pong.lua`, `run demo.lua`, `run music.lua`, or `repl`. Create a program with `make game.lua`, then `edit game.lua`, Save, and `run game.lua`. Ctrl+C or F10 stops the current program; F11 toggles fullscreen. The terminal and editor use the same 300×246 text raster. Graphics open separately on demand. Guest files live in `fs/`, which persists locally. Back up your own `fs/` before updating; do not overwrite personal programs or `.shellrc`.

### Settings

Use `turbo 60` in the shell to select speed (local accepted range 1–600, default 20). The emulator preserves your choice across programs. Optional emulator settings in `fs/.shellrc`:

```text
set RESOLUTION 100x82
set VRAM 16
set CALLBACK_ACCOUNTING approx
set FULLSPEED_LUAU off
```

`RESOLUTION` sets the graphics framebuffer, not the text raster; positive dimensions up to 4096 are accepted locally. `VRAM` is in KiB. Restart after changing startup settings. `CALLBACK_ACCOUNTING strict` counts all explicit loop entries equally; `approx` is an empirical approximation for native callback accounting, not an exact hardware model. Keep `FULLSPEED_LUAU` off for accurate comparisons. The old function-bypass `FULLSPEED` is retired. For automation, `COMMO_STDIO=1` enables a standard-input/output shell and `RUN_SCRIPT` can select a startup script.

## Tests

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Without SDL3 or Luau, run the scheduler, terminal and editor/metadata tests alone:

```sh
cmake -S . -B build-unit -DCOMMO_SCHEDULER_ONLY=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-unit --parallel
ctest --test-dir build-unit --output-on-failure
```

## Programming and compatibility

See [SKILL.md](SKILL.md) for the Commodiesel API and measured scheduler behavior. The emulator implements the main shell, text/editor, textures, sprites, palette, basic synthesized audio, keyboard/controllers, local files, Luau loading and task scheduling. It is not a complete Roblox environment. Networking, physical expansions/sensors, Roblox sample audio, shell locking, some Roblox type identities and exact error wrappers are incomplete or absent. Native callback timing, negative-scale rendering and exact layer-priority behavior are approximations or unverified. The terminal font is a bitmap reconstruction, not the official Silkscreen font asset. The dependency-free tests pass; full SDL/Luau integration and the new GitHub workflow still need a successful build on a dependency-equipped machine.
