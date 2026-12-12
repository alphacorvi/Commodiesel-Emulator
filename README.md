# Commodiesel Emulator

A standalone Commodiesel-style virtual computer emulator written in **C++20**, using SDL3 for graphics and audio and the Luau VM for scripting.

The project aims to reproduce the behavior of Commodiesel in CRDG while providing optional unrestricted execution modes for local development, debugging, and performance testing. Its CPU scheduler is based on measurements taken from the original Commodiesel environment, rather than the older documented throttle rules.

## Features

- Luau scripting with `run`, `load()`, `require()`, spawned tasks, and a virtual filesystem rooted at `fs/`.
- Experimental Commodiesel CPU throttling with independent per-thread budgets and Turbo settings from 1 to 600.
- Independent API-function and Luau fullspeed modes.
- SDL3 graphics, sprites, textures, the Commodiesel 256-colour palette, and audio.
- Configurable framebuffer resolution, VRAM capacity, window scale, and fullscreen mode.
- Keyboard/controller input, GPIO emulation, and a terminal shell.
- Scheduler and compiler instrumentation regression tests.

## Building

### Requirements

- C++20-capable compiler (Visual Studio 2022, GCC, or Clang)
- CMake 3.24 or newer
- Git and an internet connection for the first dependency download
- Platform-specific SDL3 build dependencies if SDL3 is not already installed

CMake uses an installed SDL3 package when available; otherwise it fetches SDL3 **3.4.14**. Luau **0.747** is fetched automatically. No precompiled executable or manually downloaded SDL3 DLL is required to build the source.

### Windows

Install Visual Studio 2022 or Build Tools with the **Desktop development with C++** workload. From the repository root, run:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
.\build\Release\commodiesel.exe
```

The build copies the matching SDL3 runtime DLL beside the executable when building against the SDL3 shared-library target.

### Linux and macOS

From the repository root:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
./build/commodiesel
```

These are intended build commands; successful builds on every platform have not yet been verified for the latest scheduler revision.

If the optional `tests/` directory is not present in your checkout, add `-DBUILD_TESTING=OFF` to the CMake configuration command.

## Configuration

Place programs and assets in `fs/`. The emulator reads `fs/.shellrc` at startup and creates a default configuration if necessary.

```text
set RESOLUTION 100x82
set VRAM 16KB
set FULLSPEED off
set FULLSPEED_LUAU off
```

| Setting | Description |
| --- | --- |
| `RESOLUTION` | Logical framebuffer dimensions, such as `100x82` or `100x40`. |
| `VRAM` | Video memory capacity. Defaults to `16KB`; `inf` enables unlimited VRAM for local testing. |
| `FULLSPEED` | Bypasses implemented API pacing, including duplicate texture upload yields and upload bandwidth limits. Does not disable Luau throttling. |
| `FULLSPEED_LUAU` | Disables compiler-injected Lua CPU checkpoints, including Turbo accounting and the provisional execution-time cap. |

Leave both fullspeed settings off for accuracy-oriented emulation. Enable both for maximum local execution speed. Neither setting removes explicit `wait()` calls or the resolution-based display FPS cap.

**Warning:** with `FULLSPEED_LUAU on`, a script that never yields or terminates can freeze the emulator. This mode intentionally disables automatic guest execution throttling.

## Shell commands

At the emulator prompt:

```text
help
list
run filename.lua
stop
turbo 60
fullspeed on
fullspeed_luau on
scale 8
fullscreen toggle
quit
```

| Command | Description |
| --- | --- |
| `run <file> [arguments]` | Execute a Luau program from `fs/`. |
| `stop` | Stop the active program. |
| `turbo <1..600>` | Set the per-thread CPU budget. Default: 20. |
| `fullspeed [on/off/toggle]` | Change or inspect API pacing mode. |
| `fullspeed_luau [on/off/toggle]` | Change or inspect Luau throttling mode. |
| `scale <1..20>` | Change the integer window scale. |
| `fullscreen [on/off/toggle]` | Control fullscreen mode. |
| `list`, `read`, `make`, `edit`, `del` | File management commands. |
| `help`, `echo`, `cls`, `quit` | Shell utilities. |

Stop the current program before changing `fullspeed_luau`, since instrumentation is selected at compilation time. Shell speed-mode changes affect the current session; edit `.shellrc` to make them persistent.

## CPU scheduler

The emulator implements the following experimental Commodiesel scheduling model:

```text
Execution budget = Turbo × 1,000 units per thread
Nominal scheduler frequency = 60 Hz
```

| Luau construct | Measured scheduler charge |
| --- | ---: |
| Numeric or generic `for` | 1 per body entry |
| `while` | 1 per body entry |
| `repeat ... until` | 1 per body entry |
| Standalone `do ... end` | 1 per entry |
| Loop exit, `break`, `continue` | No additional charge detected |
| `if`, `elseif`, `else`, function entry and return | No additional charge detected |
| Basic arithmetic and built-in calls | No additional charge detected in tested cases |

Zero-iteration `for` and `while` loops consume no loop-body units. Nested loops accumulate the charges of their executed bodies. The `do` associated with a `for` or `while` is not a separate standalone-block charge.

Each scheduled worker has independent logical accounting. The emulator executes workers cooperatively on one host thread; independent budgets do not imply physical parallelism.

| Turbo | Units per scheduling turn | Theoretical units/sec at 60 Hz, per thread |
| ---: | ---: | ---: |
| 1 | 1,000 | 60,000 |
| 20 | 20,000 | 1,200,000 |
| 30 | 30,000 | 1,800,000 |
| 60 | 60,000 | 3,600,000 |
| 100 | 100,000 | 6,000,000 |
| 600 | 600,000 | 36,000,000 |

These are scheduler-budget ceilings, not guaranteed native Luau throughput. Turbo 600 was accepted by the original environment; its actual maximum and sustained high-Turbo behavior have not been established.

### Timing and waits

- Budget exhaustion causes automatic suspension; measured suspensions on a stable server averaged about 16.56 ms.
- Changing Turbo preserves consumed units in the tested cases.
- Explicit `wait()` uses an experimentally derived credit rounded to the strictly next 256-unit boundary, capped at the Turbo budget. Consecutive waits without intervening charged work do not stack credit.
- `wait()` and `task.wait()` return actual elapsed time using a monotonic clock. Wake deadlines and `os.clock()` use nanosecond-based timing.
- A **provisional 5 ms execution-time limit per scheduled resume** is checked at instrumented checkpoints. This threshold was reported by a community tester; its precise scope and enforcement in the original environment are not independently verified. Straight-line code and native calls may run beyond the threshold between checkpoints.
- Cooling is not implemented.

The scheduling model is an approximation derived from benchmark results, not a copy of the original Commodiesel scheduler.

## Display and VRAM

Display refresh is capped separately from CPU scheduling:

```text
Display FPS = 60 / ceil((width × height) / 2048)
```

| Resolution | Theoretical display FPS cap |
| --- | ---: |
| 100×40 | 30 |
| 90×68 | 20 |
| 100×82 | 12 |
| 144×108 | 7.5 |

Small framebuffers up to 100×82 use their configured dimensions at the selected window scale. Larger framebuffers retain the compact window sizing used by the existing display implementation. Rendering is centered and clipped to the logical framebuffer.

The default VRAM capacity is 16 KiB. Framebuffer size, texture storage, and upload pacing are separate concerns; unlimited VRAM and fullspeed modes are optional local extensions.

## Tests and development

With `tests/` present and `BUILD_TESTING` enabled:

```bash
ctest --test-dir build -C Release --output-on-failure
```

- `scheduler_test`: standalone regression tests for budget accounting, explicit wait credit, independent thread budgets, Turbo changes, and the provisional time cap.
- `instrument_test`: Luau source instrumentation regression tests.
- `scheduler_smoke.lua`: runtime check; copy it into `fs/`, turn both fullspeed modes off, and run `run scheduler_smoke.lua`.

The dependency-free scheduler test has passed. A complete SDL3/Luau build and runtime validation of this revision remain outstanding. The scripting API is defined in `src/bindings.cpp` and `src/bindings.hpp`.

## Project layout

```text
src/
  main.cpp             Shell, application and runtime scheduling
  bindings.cpp/.hpp    Commodiesel scripting API
  cpu_scheduler.hpp    CPU budget and timing model
  cpu_instrument.*     Luau source instrumentation
  palette.*            256-colour palette
  file_utils.*         Filesystem helpers
tests/                 Optional regression and smoke tests
fs/                    Programs, assets and local configuration
CMakeLists.txt          Build configuration
README.md               Project documentation
```

If the repository has a configured GitHub Actions build workflow, successful runs may provide downloadable artifacts under **Actions**. Check the repository's **Releases** page for any published binaries. The source build instructions above do not require either facility.

## Dependencies and licensing

- [SDL3](https://github.com/libsdl-org/SDL) — zlib license.
- [Luau](https://github.com/luau-lang/luau) — MIT license.

Third-party dependencies retain their respective licenses. The original project documentation did not specify a license for the emulator's own source; consult any repository `LICENSE` file before redistributing it.

## Status

This is a work-in-progress compatibility emulator. The current scheduler is based on measured behavior, with unresolved details around exact timing limits, wake scheduling, and API fidelity. Unrestricted modes are provided for development and benchmarking, not as claims of original hardware behavior.
