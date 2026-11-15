# Third-party components

- **SDL3** — https://github.com/libsdl-org/SDL — zlib license (see https://github.com/libsdl-org/SDL/blob/main/LICENSE.txt). The supplied `runtime/windows/SDL3.dll` is a Windows x64 SDL3 runtime binary identified as SDL3 release 3.4.14; it is not a development SDK. During a Windows source build, CMake copies the SDL3 DLL produced/found by the selected SDK beside the executable.
- **Luau** — https://github.com/luau-lang/luau — MIT license (see https://github.com/luau-lang/luau/blob/master/LICENSE.txt). Luau's source is retrieved by CMake during configuration, rather than being bundled in this ZIP.

No ownership claim over third-party projects or their licenses is implied. The license for the project-specific C++ source should be selected by the source owner before publishing it for unrestricted reuse.
