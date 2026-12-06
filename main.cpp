#define SDL_MAIN_HANDLED
#include "bindings.hpp"
#include "cpu_instrument.hpp"
#include "file_utils.hpp"

#include <SDL3/SDL.h>
#include <atomic>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#ifdef __linux__
#include <unistd.h>
#include <spawn.h>
#include <sys/stat.h>
extern char** environ;
#endif

#include "Luau/Compiler.h"

static void PrintLuaError(lua_State* thread, std::string_view fallback) {
    // Do not call a user-defined __tostring on an errored coroutine.
    const char* message = lua_tostring(thread, -1);
    std::cerr << (message ? std::string_view(message) : fallback) << '\n';

    const char* trace = lua_debugtrace(thread);
    if (trace && *trace) {
        std::cerr << trace << '\n';
    }
}

static std::optional<std::string> ReadEnvironmentVariable(const char* name) {
#ifdef _MSC_VER
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || !value) {
        return std::nullopt;
    }
    std::string result(value);
    std::free(value);
    return result;
#else
    const char* value = std::getenv(name);
    return value ? std::optional<std::string>(value) : std::nullopt;
#endif
}

static bool WriteMonoWav16(const std::filesystem::path& path, const std::vector<float>& samples, int sampleRate) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) return false;

    const std::uint16_t channels = 1;
    const std::uint16_t bitsPerSample = 16;
    const std::uint32_t byteRate = static_cast<std::uint32_t>(sampleRate) * channels * (bitsPerSample / 8);
    const std::uint16_t blockAlign = channels * (bitsPerSample / 8);
    const std::uint32_t dataSize = static_cast<std::uint32_t>(samples.size() * sizeof(std::int16_t));
    const std::uint32_t riffSize = 36u + dataSize;

    ofs.write("RIFF", 4);
    ofs.write(reinterpret_cast<const char*>(&riffSize), sizeof(riffSize));
    ofs.write("WAVE", 4);
    ofs.write("fmt ", 4);
    const std::uint32_t fmtSize = 16;
    const std::uint16_t formatTag = 1;
    ofs.write(reinterpret_cast<const char*>(&fmtSize), sizeof(fmtSize));
    ofs.write(reinterpret_cast<const char*>(&formatTag), sizeof(formatTag));
    ofs.write(reinterpret_cast<const char*>(&channels), sizeof(channels));
    ofs.write(reinterpret_cast<const char*>(&sampleRate), sizeof(sampleRate));
    ofs.write(reinterpret_cast<const char*>(&byteRate), sizeof(byteRate));
    ofs.write(reinterpret_cast<const char*>(&blockAlign), sizeof(blockAlign));
    ofs.write(reinterpret_cast<const char*>(&bitsPerSample), sizeof(bitsPerSample));
    ofs.write("data", 4);
    ofs.write(reinterpret_cast<const char*>(&dataSize), sizeof(dataSize));

    for (float sample : samples) {
        float s = sample;
        if (s > 1.0f) s = 1.0f;
        if (s < -1.0f) s = -1.0f;
        const std::int16_t pcm = static_cast<std::int16_t>(std::lrint(s * 32767.0f));
        ofs.write(reinterpret_cast<const char*>(&pcm), sizeof(pcm));
    }
    return true;
}

static bool LaunchExternalEditor(const std::filesystem::path& path) {
#ifdef _WIN32
    std::string cmd = "notepad \"" + path.string() + "\"";
    int rc = std::system(cmd.c_str());
    return rc == 0;
#else
    (void)path;
    return false;
#endif
}

static void PrintBanner() {
    // Set terminal text to green
    std::cout << "\x1b[32m";
    std::cout << "system check: success\n\n";
    std::cout << "shell version 0.1\n\n";
    std::cout << "basic commands:\n";
    std::cout << "help -// list all builtin commands\n";
    std::cout << "echo -// write arguments to the output\n";
    std::cout << "list -// list files\n";
    std::cout << "read -// write file contents to output [filename]\n";
    std::cout << "make -// create a new file [filename -c contents]\n\n";
    // Leave colour green for all subsequent output (matches desired styling)
    std::cout << "shell:/> ";
    std::cout.flush();
}

static void EnsureFsRoot(Runtime& rt) {
    std::filesystem::path exeBase;
    if (const char* sdlbase = SDL_GetBasePath()) {
        exeBase = std::filesystem::path(sdlbase);
    } else {
        exeBase = std::filesystem::current_path();
    }

    std::vector<std::filesystem::path> candidates;
    auto pushChain = [&](std::filesystem::path p) {
        for (int i = 0; i < 5 && !p.empty(); ++i) {
            candidates.push_back(p / "fs");
            p = p.parent_path();
        }
    };
    // Prefer the working directory chain first (user usually starts from repo root)
    pushChain(std::filesystem::current_path());
    // Then the executable location chain (e.g., build/Release)
    pushChain(exeBase);

    auto isBuildDir = [](const std::filesystem::path& p) {
        auto parent = p.parent_path().filename().string();
        auto gparent = p.parent_path().parent_path().filename().string();
        return parent == "Release" || parent == "Debug" || parent == "build" || gparent == "build";
    };

    std::filesystem::path fsPath;
    // First pick a non-build fs if available
    for (const auto& c : candidates) {
        if (std::filesystem::exists(c) && !isBuildDir(c)) {
            fsPath = c;
            break;
        }
    }
    // Otherwise fall back to any existing fs
    if (fsPath.empty()) {
        for (const auto& c : candidates) {
            if (std::filesystem::exists(c)) {
                fsPath = c;
                break;
            }
        }
    }
    if (fsPath.empty()) fsPath = std::filesystem::current_path() / "fs";

    rt.fs_root = fsPath.string();
    std::filesystem::create_directories(rt.fs_root);

}

struct ShellResolution {
    int width = 100;
    int height = 82;
    bool fullspeed = false;
    bool hostfast = false;
    bool unlimited_vram = false;
    std::size_t vram_kb = 16;
};

static ShellResolution ReadOrCreateShellResolution(const std::filesystem::path& fsRoot) {
    const auto config = fsRoot / ".shellrc";
    if (!std::filesystem::exists(config)) {
        std::ofstream out(config);
        if (out) out << "# Commodiesel shell configuration\nset RESOLUTION 100x82\nset FULLSPEED off\nset HOSTFAST off\nset VRAM 16KB\n";
    }
    ShellResolution resolution;
    std::ifstream in(config);
    std::string line;
    while (std::getline(in, line)) {
        const auto comment = line.find('#');
        if (comment != std::string::npos) line.erase(comment);
        std::istringstream words(line);
        std::string command, key, value;
        if (!(words >> command >> key >> value)) continue;
        if (command != "set") continue;
        if (key == "FULLSPEED") {
            if (value == "1" || value == "on" || value == "true") resolution.fullspeed = true;
            else if (value == "0" || value == "off" || value == "false") resolution.fullspeed = false;
            else std::cerr << "Ignoring invalid .shellrc FULLSPEED: " << value << '\n';
            continue;
        }
        if (key == "HOSTFAST") {
            if (value == "1" || value == "on" || value == "true") resolution.hostfast = true;
            else if (value == "0" || value == "off" || value == "false") resolution.hostfast = false;
            else std::cerr << "Ignoring invalid .shellrc HOSTFAST: " << value << '\n';
            continue;
        }
        if (key == "VRAM") {
            std::string normalized = value;
            for (char& ch : normalized) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (normalized == "inf" || normalized == "infinite" || normalized == "unlimited") {
                resolution.unlimited_vram = true;
                continue;
            }
            if (normalized.size() >= 2 && normalized.substr(normalized.size() - 2) == "kb")
                normalized.resize(normalized.size() - 2);
            try {
                std::size_t consumed = 0;
                const unsigned long long kb = std::stoull(normalized, &consumed, 10);
                if (consumed == normalized.size() && !normalized.empty() && normalized[0] != '-' &&
                    kb >= 1 && kb <= static_cast<unsigned long long>((std::numeric_limits<std::size_t>::max)() / 1024)) {
                    resolution.vram_kb = static_cast<std::size_t>(kb);
                    resolution.unlimited_vram = false;
                } else {
                    std::cerr << "Ignoring invalid .shellrc VRAM: " << value << '\n';
                }
            } catch (const std::exception&) {
                std::cerr << "Ignoring invalid .shellrc VRAM: " << value << '\n';
            }
            continue;
        }
        if (key != "RESOLUTION") continue;
        const auto separator = value.find_first_of("xX");
        if (separator == std::string::npos) continue;
        try {
            const auto wstr = value.substr(0, separator);
            const auto hstr = value.substr(separator + 1);
            std::size_t wend = 0, hend = 0;
            const long w = std::stol(wstr, &wend);
            const long h = std::stol(hstr, &hend);
            if (wend == wstr.size() && hend == hstr.size() &&
                w >= 1 && h >= 1 && w <= 4096 && h <= 4096) {
                resolution.width = static_cast<int>(w);
                resolution.height = static_cast<int>(h);
            } else {
                std::cerr << "Ignoring invalid .shellrc RESOLUTION: " << value << '\n';
            }
        } catch (const std::exception&) {
            std::cerr << "Ignoring invalid .shellrc RESOLUTION: " << value << '\n';
        }
    }
    return resolution;
}

// Use the configured logical framebuffer dimensions for small displays.
// Keep the existing compact 100x82 window bound for larger resolutions.
// In particular, 100x40 at scale 8 creates an 800x320 window, not 800x656.
static SDL_Point DefaultWindowSize(const Runtime& rt) {
    const int maxWindowWidth = 100 * rt.window_scale;
    const int maxWindowHeight = 82 * rt.window_scale;
    if (rt.fb_width > 0 && rt.fb_width <= 100 && rt.fb_height > 0 && rt.fb_height <= 82) {
        return SDL_Point{rt.fb_width * rt.window_scale, rt.fb_height * rt.window_scale};
    }
    return SDL_Point{maxWindowWidth, maxWindowHeight};
}

static void ResetRuntime(Runtime& rt) {
    rt.textures.clear();
    rt.sprites.clear();
    rt.next_texture_id = 1;
    rt.next_sprite_id = 1;
    rt.render = RenderState{};
    rt.control_callbacks.clear();
    rt.gpio_callbacks.clear();
    rt.gpio_voltage.assign(10, 0.0);
    rt.gpio_colour.assign(10, 0);
    rt.control_joy[0] = {0, 0};
    rt.control_joy[1] = {0, 0};
    rt.control_a[0] = rt.control_a[1] = false;
    rt.control_b[0] = rt.control_b[1] = false;
    rt.control_start[0] = rt.control_start[1] = false;
    rt.control_select[0] = rt.control_select[1] = false;
    rt.tasks.clear();
    rt.next_task_id = 2;
    rt.last_scheduled_id = 0;
    rt.next_connection_id = 1;
    LockRuntimeAudio(rt);
    rt.audio = AudioState{};
    UnlockRuntimeAudio(rt);
    rt.script_thread = nullptr;
    rt.script_thread_ref = LUA_NOREF;
    rt.script_waiting = false;
    rt.script_wait_until = 0;
    rt.stop_script_requested = false;
    rt.stop_script_message.clear();

    rt.extra_vram_bytes = 0;
    rt.max_task_threads = 8;
    rt.cycles_left = rt.turbo; // preserve shell-selected turbo across runs
    rt.frame_index = 0;
    rt.frame_start_ns = SDL_GetTicksNS();
    rt.upload_pixels_left = 0;
    SDL_Texture* replacement = nullptr;
    if (rt.renderer) {
        replacement =
            SDL_CreateTexture(rt.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, rt.fb_width, rt.fb_height);
    }
    if (replacement) {
        SDL_SetTextureScaleMode(replacement, SDL_SCALEMODE_NEAREST);
        SDL_Texture* previous = rt.framebuf;
        rt.framebuf = replacement;
        // Resolution comes from fs/.shellrc and survives script resets.
        if (rt.window) {
            const SDL_Point size = DefaultWindowSize(rt);
            SDL_SetWindowSize(rt.window, size.x, size.y);
        }
        if (previous) SDL_DestroyTexture(previous);
    }
}

static void StopActiveScript(Runtime& rt, const std::string& reason = {}) {
    if (!reason.empty()) {
        std::cerr << reason << "\n";
    }
    if (rt.L) {
        lua_close(rt.L);
    }
    rt.L = nullptr;
    // Lua registry references, textures, sprites, callbacks, tasks, audio, and
    // framebuffer state are all owned by the script that just stopped.
    ResetRuntime(rt);
}

static void ContainHostException(Runtime& rt, const char* detail) noexcept {
    std::cerr << "host exception; script stopped";
    if (detail && detail[0] != '\0') {
        std::cerr << ": " << detail;
    }
    std::cerr << "\n";
    try {
        StopActiveScript(rt);
    } catch (...) {
        // Recovery itself must never let a C++ exception escape the shell loop.
        rt.L = nullptr;
        rt.script_thread = nullptr;
        rt.script_thread_ref = LUA_NOREF;
        rt.script_waiting = false;
        rt.stop_script_requested = false;
        rt.stop_script_message.clear();
        rt.tasks.clear();
    }
}

static void ApplyWindowScale(Runtime& rt, int scale) {
    if (scale < 1) scale = 1;
    if (scale > 20) scale = 20;
    rt.window_scale = scale;
    if (!rt.window) return;
    const Uint64 flags = SDL_GetWindowFlags(rt.window);
    if ((flags & SDL_WINDOW_FULLSCREEN) != 0) return;
    const SDL_Point size = DefaultWindowSize(rt);
    SDL_SetWindowSize(rt.window, size.x, size.y);
}

static void ToggleFullscreen(Runtime& rt, bool enable) {
    if (!rt.window) return;
    SDL_SetWindowFullscreen(rt.window, enable);
}

static void PushArguments(lua_State* L, const std::vector<std::string>& args) {
    lua_createtable(L, static_cast<int>(args.size()), 0);
    for (std::size_t i = 0; i < args.size(); ++i) {
        lua_pushstring(L, args[i].c_str());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setglobal(L, "arguments");
}

static bool RunScript(Runtime& rt, const std::filesystem::path& path, const std::vector<std::string>& args) {
    // Close any previous script state
    if (rt.L) {
        StopActiveScript(rt);
    }
    std::string code;
    if (!ReadTextFile(path, code)) {
        std::cerr << "Unable to open " << path << "\n";
        return false;
    }
    rt.L = luaL_newstate();
    if (!rt.L) return false;
    RegisterBindings(rt);
    PushArguments(rt.L, args);
    // Run the script on a private scheduler thread so wait() can yield safely.
    rt.script_thread = lua_newthread(rt.L);
    rt.script_thread_ref = lua_ref(rt.L, -1);  // keep alive in registry
    lua_pop(rt.L, 1);                          // pop thread
    rt.script_waiting = false;
    rt.script_wait_until = 0;

    Luau::CompileOptions opts;
    std::string bytecode;
    try {
        bytecode = Luau::compile(InstrumentCommodieselCycles(code), opts);
    } catch (const Luau::CompileError& e) {
        std::cerr << e.what() << "\n";
        StopActiveScript(rt);
        return false;
    }
    if (bytecode.empty()) {
        StopActiveScript(rt);
        return false;
    }
    if (luau_load(rt.script_thread, path.filename().string().c_str(), bytecode.c_str(), bytecode.size(), 0) != 0) {
        PrintLuaError(rt.script_thread, "script load error (non-string)");
        StopActiveScript(rt);
        return false;
    }

    rt.cycles_left = rt.turbo;
    rt.frame_start_ns = SDL_GetTicksNS();
    int status = lua_resume(rt.script_thread, nullptr, 0);
    if (status != LUA_YIELD && status != LUA_OK) {
        PrintLuaError(rt.script_thread, "script runtime error (non-string)");
        StopActiveScript(rt);
        return false;
    }
    if (status == LUA_OK) {
        // Keep runtime loaded until explicit `stop`.
        if (rt.script_thread_ref != LUA_NOREF) lua_unref(rt.L, rt.script_thread_ref);
        rt.script_thread_ref = LUA_NOREF;
        rt.script_thread = nullptr;
        rt.script_waiting = false;
        rt.script_wait_until = 0;
    }
    return true;
}

// One shared budget and a round-robin cursor, including the main script.
// Snapshot IDs (not vector references) because resumed code can spawn tasks.
static void RunScheduledFrame(Runtime& rt) {
    if (!rt.L) return;
    auto cleanup = [&] {
        for (auto it = rt.tasks.begin(); it != rt.tasks.end();) {
            if (it->cancelled) { lua_unref(rt.L, it->ref); it = rt.tasks.erase(it); }
            else ++it;
        }
    };
    cleanup();
    std::vector<std::uint64_t> ready;
    const auto now = SDL_GetTicks();
    if (rt.script_thread && (!rt.script_waiting || now >= rt.script_wait_until)) ready.push_back(1);
    for (const auto& t : rt.tasks) {
        if (t.waiting && now < t.wait_until) continue;
        // Preserve delivery order for each connection, even if it yields.
        if (t.connection_id != 0 && std::any_of(rt.tasks.begin(), rt.tasks.end(), [&](const Task& earlier) {
            return !earlier.cancelled && earlier.id < t.id && earlier.connection_id == t.connection_id;
        })) continue;
        ready.push_back(t.id);
    }
    std::sort(ready.begin(), ready.end());
    std::rotate(ready.begin(), std::upper_bound(ready.begin(), ready.end(), rt.last_scheduled_id), ready.end());
    for (const auto id : ready) {
        if (rt.stop_script_requested) break;
        if (SDL_GetTicksNS() - rt.frame_start_ns >= rt.slice_budget_ns ||
            (!rt.fullspeed_functions && rt.cycles_left <= 0)) break;
        if (id == 1) {
            rt.script_waiting = false;
            rt.last_scheduled_id = id;
            const int status = lua_resume(rt.script_thread, nullptr, 0);
            if (status == LUA_OK) {
                lua_unref(rt.L, rt.script_thread_ref);
                rt.script_thread_ref = LUA_NOREF;
                rt.script_thread = nullptr;
                rt.script_wait_until = 0;
                rt.script_waiting = false;
            } else if (status != LUA_YIELD) {
                PrintLuaError(rt.script_thread, "script runtime error (non-string)");
                StopActiveScript(rt);
                return;
            }
            continue;
        }
        auto find = [&] { return std::find_if(rt.tasks.begin(), rt.tasks.end(), [&](const Task& t) { return t.id == id; }); };
        auto it = find();
        if (it == rt.tasks.end() || it->cancelled) continue;
        auto* thread = it->thread;
        const int nargs = it->resume_args;
        it->resume_args = 0;
        it->waiting = false;
        rt.last_scheduled_id = id;
        const int status = lua_resume(thread, nullptr, nargs);
        // A spawn can reallocate tasks, so reacquire the iterator.
        it = find();
        if (status == LUA_OK) {
            if (it != rt.tasks.end()) it->cancelled = true;
        } else if (status != LUA_YIELD) {
            PrintLuaError(thread, "task/event runtime error (non-string)");
            StopActiveScript(rt);
            return;
        }
    }
    cleanup();
}

static void ShellLoop(Runtime& rt) {
    struct InputState {
        std::queue<std::string> cmdQueue;
        std::mutex qmtx;
        std::atomic<bool> input_done{false};
    };
    auto inputState = std::make_shared<InputState>();
    // Match the documented Commodiesel 60 Hz script/CPU frame scheduler.
    constexpr double kShellTickSeconds = 1.0 / 60.0;
    const Uint64 perfFreq = SDL_GetPerformanceFrequency();
    const Uint64 tickCounts = perfFreq >= 60ULL ? (perfFreq + 59ULL) / 60ULL : 1ULL;
    Uint64 nextTick = SDL_GetPerformanceCounter();

    // User-requested *display* cap: FPS = 60 / ceil((width * height) / 2048).
    // This is separate from SKILL.md's 2048 changed-texture-pixel upload budget
    // and does not slow Lua scheduling or depend on FULLSPEED.
    const Uint64 framebufferPixels = static_cast<Uint64>(rt.fb_width) * static_cast<Uint64>(rt.fb_height);
    const Uint64 resolutionSteps = (framebufferPixels + 2047ULL) / 2048ULL;
    const Uint64 renderSteps = rt.hostfast ? 1ULL : std::max<Uint64>(1ULL, resolutionSteps);
    const Uint64 renderTickCounts = tickCounts * renderSteps;
    Uint64 nextRender = nextTick;
    std::cout << "display FPS cap: " << (60.0 / static_cast<double>(renderSteps))
              << " (" << rt.fb_width << "x" << rt.fb_height << ")"
              << "; function fullspeed: " << (rt.fullspeed_functions ? "on" : "off")
              << "; CPU slice: " << rt.slice_budget_ns / 1000000ULL << " ms"
              << "; HOSTFAST: " << (rt.hostfast ? "on" : "off")
              << "; texture budget: " << (rt.hostfast ? "unlimited" : "2048 pixels/tick") << '\n';
    const bool autoExitOnStdinClose = ReadEnvironmentVariable("AUTO_EXIT_ON_STDIN_CLOSE").has_value();

    // Optional one-shot auto-run via environment variable RUN_SCRIPT (value = filename plus optional args)
    if (const auto autoRun = ReadEnvironmentVariable("RUN_SCRIPT")) {
        std::lock_guard<std::mutex> lk(inputState->qmtx);
        inputState->cmdQueue.push(std::string("run ") + *autoRun);
    }
    PrintBanner();

    // background thread to read stdin so UI stays responsive
    std::thread inputThread([state = inputState] {
        std::string line;
        while (std::getline(std::cin, line)) {
            std::lock_guard<std::mutex> lk(state->qmtx);
            state->cmdQueue.push(line);
        }
        state->input_done = true;
    });
    inputThread.detach();  // prevent terminate on exit if still waiting on stdin

    while (rt.running) {
        try {
        // Keep the 60 Hz script/CPU scheduler capped, regardless of FULLSPEED.
        Uint64 nowPc = SDL_GetPerformanceCounter();
        if (nowPc < nextTick) {
            Uint64 remainCounts = nextTick - nowPc;
            Uint32 remainMs = static_cast<Uint32>((remainCounts * 1000ULL) / perfFreq);
            if (remainMs > 0) SDL_Delay(remainMs);
            while (SDL_GetPerformanceCounter() < nextTick) {
                SDL_Delay(0);
            }
        }
        Uint64 frameStartPc = SDL_GetPerformanceCounter();
        nextTick += tickCounts;
        if (frameStartPc > nextTick + tickCounts * 4) {
            // If we're far behind, resync instead of running permanently fast/slow.
            nextTick = frameStartPc + tickCounts;
        }

        PumpEvents(rt);
        // SKILL.md: 2048 changed texture pixels per 60Hz CPU tick.
        // Rendering only every N ticks must not reduce upload throughput;
        // accumulate that allowance for the next displayed frame.
        const int uploadCapacity = static_cast<int>(resolutionSteps * 2048ULL);
        rt.upload_pixels_left = (rt.upload_pixels_left + 2048 < uploadCapacity)
                                    ? (rt.upload_pixels_left + 2048) : uploadCapacity;
        const Uint64 renderNow = SDL_GetPerformanceCounter();
        if (renderNow >= nextRender) {
            RenderFrame(rt);
            rt.upload_pixels_left = 0;
            // Don't catch up with a burst of frames after an expensive update.
            nextRender = renderNow + (renderTickCounts > 0 ? renderTickCounts : 1ULL);
        }
        ++rt.frame_index;
        rt.cycles_left = rt.turbo;
        rt.frame_start_ns = SDL_GetTicksNS();

        // Stable fixed dt for compatibility timing.
        double dt = kShellTickSeconds;
        if (rt.L) {
            lua_pushnumber(rt.L, dt);
            lua_setglobal(rt.L, "dt");
        }

        if (rt.stop_script_requested && rt.L) {
            StopActiveScript(rt, rt.stop_script_message);
        }

        std::string line;
        {
            std::lock_guard<std::mutex> lk(inputState->qmtx);
            if (!inputState->cmdQueue.empty()) {
                line = std::move(inputState->cmdQueue.front());
                inputState->cmdQueue.pop();
            }
        }
        if (line.empty()) {
            SDL_Delay(0);
            // Optional non-interactive mode: exit if stdin is closed and no program is loaded.
            if (autoExitOnStdinClose && inputState->input_done && !rt.L) rt.running = false;
            // also continue running any active script coroutine
        }

        RunScheduledFrame(rt);
        if (rt.stop_script_requested && rt.L) StopActiveScript(rt, rt.stop_script_message);

        // No command to process this tick; keep rendering and continue
        if (line.empty()) continue;

        std::istringstream iss(line);
        std::string cmd;
        iss >> cmd;
        if (cmd == "quit" || cmd == "exit") {
            rt.running = false;
            break;
        } else if (cmd == "help") {
            std::cout << "edit -// edit file contents [filename]\n";
            std::cout << "del -// permanently delete a file [filename]\n";
            std::cout << "echo -// write arguments to the output\n";
            std::cout << "read -// write file contents to output [filename]\n";
            std::cout << "help -// list all builtin commands\n";
            std::cout << "list -// list files\n";
            std::cout << "stop -// end running program\n";
            std::cout << "make -// create a new file [filename -c contents]\n";
            std::cout << "run -// execute .lua files [filename] [arguments]\n";
            std::cout << "cls -// clear text in terminal\n";
            std::cout << "turbo -// CPU cycles/frame [1..60] (default 20)\n";
            std::cout << "scale -// set integer window scale [1..20]\n";
            std::cout << "fullscreen -// set fullscreen [on|off|toggle]\n";
            std::cout << "shell:/> ";
        } else if (cmd == "echo") {
            std::string rest;
            std::getline(iss >> std::ws, rest);
            std::cout << rest << "\n";
            std::cout << "shell:/> ";
        } else if (cmd == "list") {
            for (const auto& entry : std::filesystem::directory_iterator(rt.fs_root)) {
                std::cout << entry.path().filename().string() << "\t";
            }
            std::cout << "\n";
            std::cout << "shell:/> ";
        } else if (cmd == "cls") {
            std::cout << "\x1B[2J\x1B[H";
            std::cout << "shell:/> ";
        } else if (cmd == "make") {
            std::string fname;
            iss >> fname;
            if (fname.empty()) {
                std::cout << "error: file name is invalid\n";
                continue;
            }
            std::string contents;
            std::string maybeFlag;
            iss >> maybeFlag;
            if (maybeFlag == "-c") {
                std::getline(iss >> std::ws, contents);
            } else if (!maybeFlag.empty()) {
                contents = maybeFlag;
                std::string rest;
                std::getline(iss, rest);
                contents += rest;
            }
            const auto path = ResolvePathWithinRoot(rt.fs_root, fname);
            if (path && WriteTextFile(*path, contents)) {
                std::cout << "created " << fname << "\n";
            } else {
                std::cout << "error: invalid path or write failed\n";
            }
            std::cout << "shell:/> ";
        } else if (cmd == "del" || cmd == "delete") {
            std::string fname;
            iss >> fname;
            if (fname.empty()) {
                std::cout << "error: filename not set\n";
                continue;
            }
            const auto path = ResolvePathWithinRoot(rt.fs_root, fname);
            std::error_code ec;
            if (path && std::filesystem::remove(*path, ec)) {
                std::cout << "deleted " << *path << "\n";
            } else {
                std::cout << "could not delete (missing?)\n";
            }
            std::cout << "shell:/> ";
        } else if (cmd == "edit") {
            std::string fname;
            iss >> fname;
            if (fname.empty()) {
                std::cout << "error: filename not set\n";
                continue;
            }
            // show current contents if present
            std::string existing;
            const auto path = ResolvePathWithinRoot(rt.fs_root, fname);
            if (!path) {
                std::cout << "error: invalid path\n";
                continue;
            }
            if (ReadTextFile(*path, existing)) {
                std::cout << "--- current " << fname << " ---\n" << existing << "--- end ---\n";
            } else {
                std::cout << "(new file)\n";
            }
            // Try external editor first
            if (LaunchExternalEditor(*path)) {
                std::cout << "opened in notepad; saved when you close it\n";
            } else {
                std::cout << "Enter lines, finish with three consecutive blank lines:\n";
                auto popLineBlocking = [&]() -> std::string {
                    std::string ln;
                    for (;;) {
                        {
                            std::lock_guard<std::mutex> lk(inputState->qmtx);
                            if (!inputState->cmdQueue.empty()) {
                                ln = std::move(inputState->cmdQueue.front());
                                inputState->cmdQueue.pop();
                                break;
                            }
                        }
                        if (inputState->input_done) break;
                        SDL_Delay(1);
                    }
                    return ln;
                };

                std::vector<std::string> lines;
                int blankStreak = 0;
                while (true) {
                    std::string buf = popLineBlocking();
                    if (buf.empty()) {
                        ++blankStreak;
                    } else {
                        blankStreak = 0;
                    }
                    lines.push_back(buf);
                    if (blankStreak >= 3) break;
                }
                // remove the 3 ending blanks
                for (int i = 0; i < 3 && !lines.empty(); ++i) lines.pop_back();
                std::string all;
                for (std::size_t i = 0; i < lines.size(); ++i) {
                    all += lines[i];
                    if (i + 1 < lines.size()) all += "\n";
                }
                if (WriteTextFile(*path, all)) std::cout << "saved " << fname << "\n";
                else std::cout << "failed to save\n";
            }
            std::cout << "shell:/> ";
        } else if (cmd == "read") {
            std::string fname;
            iss >> fname;
            if (fname.empty()) {
                std::cout << "error: filename not set\n";
                continue;
            }
            std::string contents;
            const auto path = ResolvePathWithinRoot(rt.fs_root, fname);
            if (path && ReadTextFile(*path, contents)) {
                std::cout << contents << "\n";
            } else {
                std::cout << "error: file not found\n";
            }
            std::cout << "shell:/> ";
        } else if (cmd == "stop") {
            if (rt.L || rt.script_thread || !rt.tasks.empty()) {
                StopActiveScript(rt);
                std::cout << "stopped\n";
            } else {
                std::cout << "error: nothing running\n";
            }
            std::cout << "shell:/> ";
        } else if (cmd == "run") {
            std::string fname;
            iss >> fname;
            std::vector<std::string> args;
            std::string arg;
            while (iss >> arg) args.push_back(arg);
            if (fname.empty()) {
                std::cout << "usage: run <filename> [args...]\n";
                continue;
            }
            try {
                const auto path = ResolvePathWithinRoot(rt.fs_root, fname);
                if (!path) {
                    std::cout << "error: invalid path\n";
                    continue;
                }
                std::cout << "running " << path->string() << "\n";
                if (!RunScript(rt, *path, args)) {
                    std::cout << "runtime error\n";
                }
            } catch (const std::exception& ex) {
                std::cerr << "C++ exception: " << ex.what() << "\n";
                StopActiveScript(rt);
            } catch (...) {
                std::cerr << "Unknown exception while running " << fname << "\n";
                StopActiveScript(rt);
            }
            std::cout << "shell:/> ";
        } else if (cmd == "turbo") {
            int speed = 0;
            if (!(iss >> speed) || speed < 1 || speed > 60) {
                std::cout << "usage: turbo <1..60> (default 20)\n";
            } else {
                rt.turbo = speed;
                rt.cycles_left = speed;
                std::cout << "turbo=" << speed << "\n";
            }
            std::cout << "shell:/> ";
        } else if (cmd == "scale") {
            int scale = 0;
            if (!(iss >> scale)) {
                std::cout << "usage: scale <1..20>\n";
            } else {
                ApplyWindowScale(rt, scale);
                std::cout << "scale set to " << rt.window_scale << "\n";
            }
            std::cout << "shell:/> ";
        } else if (cmd == "fullscreen") {
            std::string mode;
            iss >> mode;
            if (mode.empty()) mode = "toggle";
            bool enable = false;
            bool valid = true;
            const bool isFs = rt.window && ((SDL_GetWindowFlags(rt.window) & SDL_WINDOW_FULLSCREEN) != 0);
            if (mode == "on" || mode == "1" || mode == "true") enable = true;
            else if (mode == "off" || mode == "0" || mode == "false") enable = false;
            else if (mode == "toggle") enable = !isFs;
            else valid = false;

            if (!valid) {
                std::cout << "usage: fullscreen [on|off|toggle]\n";
            } else {
                ToggleFullscreen(rt, enable);
                std::cout << "fullscreen " << (enable ? "on" : "off") << "\n";
            }
            std::cout << "shell:/> ";
        } else {
            // ignore unknown input (prevents prompt spam when stdin carries script lines)
            std::cout << "shell:/> ";
        }
        } catch (const std::exception& exception) {
            ContainHostException(rt, exception.what());
            nextTick = SDL_GetPerformanceCounter() + tickCounts;
            std::cout << "shell:/> ";
        } catch (...) {
            ContainHostException(rt, "unknown native failure");
            nextTick = SDL_GetPerformanceCounter() + tickCounts;
            std::cout << "shell:/> ";
        }
    }
}

#ifdef __linux__
static bool IsPipe(int fd) {
    struct stat info{};
    return fstat(fd, &info) == 0 && (S_ISFIFO(info.st_mode) || S_ISSOCK(info.st_mode));
}

// Linux file managers start ELF executables without a terminal. Re-exec the
// same program inside an installed terminal, without shell interpolation.
static int LaunchLinuxTerminal(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--no-terminal" || std::string_view(argv[i]) == "--terminal-child") return 0;
    }
    if (isatty(STDIN_FILENO) || isatty(STDOUT_FILENO) || IsPipe(STDIN_FILENO) ||
        ReadEnvironmentVariable("RUN_SCRIPT") || ReadEnvironmentVariable("AUTO_EXIT_ON_STDIN_CLOSE")) return 0;
    if (!ReadEnvironmentVariable("DISPLAY") && !ReadEnvironmentVariable("WAYLAND_DISPLAY")) return 0;
    std::error_code ec;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (ec) return -1;
    std::vector<std::vector<std::string>> candidates = {
        {"xdg-terminal-exec"}, {"konsole", "-e"}, {"kitty"}, {"alacritty", "-e"},
        {"foot"}, {"wezterm", "start", "--"}, {"gnome-terminal", "--"},
        {"xfce4-terminal", "-x"}, {"mate-terminal", "-x"}, {"xterm", "-e"},
        {"lxterminal", "-e"}, {"tilix", "-e"}
    };
    if (const auto configured = ReadEnvironmentVariable("TERMINAL"); configured && !configured->empty()) {
        // TERMINAL is an executable path/name, not a shell command. Reuse the
        // appropriate known argument convention when possible.
        const auto name = std::filesystem::path(*configured).filename().string();
        auto found = std::find_if(candidates.begin(), candidates.end(), [&](const auto& c) { return c[0] == name; });
        auto chosen = found != candidates.end() ? *found : std::vector<std::string>{*configured, "-e"};
        chosen[0] = *configured;
        candidates.insert(candidates.begin(), std::move(chosen));
    }
    for (auto& command : candidates) {
        command.push_back(exe.string());
        command.push_back("--terminal-child");
        for (int i = 1; i < argc; ++i) command.emplace_back(argv[i]);
        std::vector<char*> args;
        for (auto& arg : command) args.push_back(arg.data());
        args.push_back(nullptr);
        pid_t child;
        if (posix_spawnp(&child, args[0], nullptr, nullptr, args.data(), environ) == 0) return 1;
    }
    return -1;
}
#endif

int main(int argc, char** argv) {
#ifdef __linux__
    const int launch = LaunchLinuxTerminal(argc, argv);
    if (launch > 0) return 0;
    if (launch < 0) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Commodiesel terminal",
            "No terminal emulator could be launched. Install konsole, kitty, alacritty, foot or xterm, or run Commodiesel from an existing terminal.", nullptr);
        return 1;
    }
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) != "--terminal-child") continue;
        std::error_code ec;
        auto dir = std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
        for (int depth = 0; !ec && depth < 5 && !dir.empty(); ++depth, dir = dir.parent_path()) {
            if (std::filesystem::is_directory(dir / "fs", ec)) { std::filesystem::current_path(dir, ec); break; }
            ec.clear();
        }
        break;
    }
#else
    (void)argc;
    (void)argv;
#endif
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        std::cerr << "SDL init failed: " << SDL_GetError() << "\n";
        return 1;
    }
    Runtime rt;
    if (const auto audioDump = ReadEnvironmentVariable("EMULATOR_AUDIO_DUMP")) {
        rt.audio_dump_enabled = true;
        rt.audio_dump_path = *audioDump;
        rt.audio_dump_samples.reserve(static_cast<std::size_t>(rt.sample_rate * 90.0));
    }
    EnsureFsRoot(rt);
    const auto configuredResolution = ReadOrCreateShellResolution(rt.fs_root);
    rt.fb_width = configuredResolution.width;
    rt.fb_height = configuredResolution.height;
    rt.hostfast = configuredResolution.hostfast;
    rt.fullspeed_functions = configuredResolution.fullspeed || rt.hostfast;
    rt.slice_budget_ns = rt.hostfast ? 14000000ULL : 8000000ULL;
    rt.unlimited_vram = configuredResolution.unlimited_vram;
    rt.base_vram_bytes = configuredResolution.vram_kb * 1024;
    const SDL_Point initialWindowSize = DefaultWindowSize(rt);
    rt.window = SDL_CreateWindow("Commodiesel", initialWindowSize.x, initialWindowSize.y,
                                 SDL_WINDOW_RESIZABLE);
    if (!rt.window) {
        std::cerr << "SDL window failed: " << SDL_GetError() << "\n";
        return 1;
    }
    rt.renderer = SDL_CreateRenderer(rt.window, nullptr);
    if (!rt.renderer) {
        std::cerr << "SDL renderer accel failed, retrying software: " << SDL_GetError() << "\n";
        rt.renderer = SDL_CreateRenderer(rt.window, "software");
    }
    if (!rt.renderer) {
        std::cerr << "SDL renderer failed: " << SDL_GetError() << "\n";
        return 1;
    }
    // The emulated display cap is controlled by the resolution formula, never VSync.
    SDL_SetRenderVSync(rt.renderer, 0);
    rt.framebuf = SDL_CreateTexture(rt.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, rt.fb_width,
                                    rt.fb_height);
    if (rt.framebuf) SDL_SetTextureScaleMode(rt.framebuf, SDL_SCALEMODE_NEAREST);
    if (!rt.framebuf) {
        std::cerr << "SDL texture failed: " << SDL_GetError() << "\n";
        return 1;
    }

    SDL_AudioSpec want{};
    want.freq = static_cast<int>(rt.sample_rate);
    want.format = SDL_AUDIO_F32;
    want.channels = 1;
    rt.audio_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &want, AudioCallback, &rt);
    if (!rt.audio_stream) {
        std::cerr << "SDL audio failed: " << SDL_GetError() << "\n";
    } else {
        SDL_AudioSpec src{};
        SDL_AudioSpec dst{};
        if (SDL_GetAudioStreamFormat(rt.audio_stream, &src, &dst) && src.freq > 0) {
            rt.sample_rate = static_cast<double>(src.freq);
        }
        SDL_ResumeAudioStreamDevice(rt.audio_stream);
    }

    EnsureFsRoot(rt);
    ShellLoop(rt);

    StopActiveScript(rt);
    if (rt.audio_stream) SDL_DestroyAudioStream(rt.audio_stream);
    if (rt.audio_dump_enabled && !rt.audio_dump_samples.empty()) {
        WriteMonoWav16(rt.audio_dump_path, rt.audio_dump_samples, static_cast<int>(rt.sample_rate));
    }
    SDL_DestroyTexture(rt.framebuf);
    SDL_DestroyRenderer(rt.renderer);
    SDL_DestroyWindow(rt.window);
    SDL_Quit();
    return 0;
}


