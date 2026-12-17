#define SDL_MAIN_HANDLED
#include "bindings.hpp"
#include "cpu_instrument.hpp"
#include "file_utils.hpp"
#include "file_metadata.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <map>
#include <limits>
#include <mutex>
#include <optional>
#include <queue>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "Luau/Compiler.h"
#if defined(__GLIBC__)
#include <malloc.h>
#endif

static void PrintLuaError(lua_State* thread, std::string_view fallback, bool runtime=false) {
    if(runtime) std::cerr << "Error occured at runtime: ";
    size_t length = 0;
    const char* message = luaL_tolstring(thread, -1, &length);
    if (message) {
        std::cerr.write(message, static_cast<std::streamsize>(length));
        std::cerr << '\n';
    } else {
        std::cerr << fallback << '\n';
    }
    lua_pop(thread, 1);

    if(runtime) return;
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

static std::optional<std::filesystem::path> ShellPath(const Runtime& rt,const std::string& name) {
    if(name.empty())return std::nullopt;
    std::string rel=name.front()=='/'?name.substr(1):rt.fs_dir.substr(1)+"/"+name;
    while(!rel.empty()&&rel.front()=='/')rel.erase(rel.begin());
    return ResolvePathWithinRoot(rt.fs_root,rel.empty()?".":rel);
}
static std::string ShellExpand(const Runtime& rt,std::string_view s){
    std::string out;
    for(std::size_t i=0;i<s.size();){if(s[i]!='$'){out+=s[i++];continue;}++i;if(i<s.size()&&s[i]=='$'){out+='$';++i;continue;}
        std::string k;if(i<s.size()&&s[i]=='{'){auto end=s.find('}',i+1);if(end==s.npos){out+='$';continue;}k=s.substr(i+1,end-i-1);i=end+1;}
        else{auto start=i;while(i<s.size()&&(std::isalnum(static_cast<unsigned char>(s[i]))||s[i]=='_'))++i;k=s.substr(start,i-start);}
        if(k.empty()){out+='$';continue;}for(char& c:k)c=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if(k=="DIR")out+=rt.fs_dir;else if(k=="USER")out+="admin";else if(auto it=rt.shell_env.find(k);it!=rt.shell_env.end())out+=it->second;
    }return out;
}
static void QueueSource(Runtime& rt,const std::string& contents){
    std::istringstream in(contents);std::vector<std::string> lines;std::string line;
    while(std::getline(in,line)){if(!line.empty()&&line.back()=='\r')line.pop_back();auto i=line.find_first_not_of(" \t");if(i!=line.npos&&line[i]!='#')lines.push_back(line.substr(i));}
    for(auto it=lines.rbegin();it!=lines.rend();++it)rt.terminal.commands.push_front(*it);
}
static bool IsShellRc(const Runtime& rt,const std::filesystem::path& p){return p==std::filesystem::weakly_canonical(std::filesystem::path(rt.fs_root)/".shellrc");}
static bool SaveShellFile(Runtime& rt,const std::filesystem::path& p,const std::string& value){if(!FileMetadata::write(rt.fs_root,p,value))return false;if(IsShellRc(rt,p))QueueSource(rt,value);return true;}
static void PrintBanner() {
    std::cout << "system check: success\n\n";
    std::cout << "shell version 0.1\n\n";
    std::cout << "basic commands:\n";
    std::cout << "help -// list all builtin commands\n";
    std::cout << "echo -// write arguments to the output\n";
    std::cout << "list -// list files, folders end with / [folder]\n";
    std::cout << "read -// write file contents to output [filename]\n";
    std::cout << "make -// create a new file [filename -c contents]\n\n";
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
    std::uint8_t textcolour=0, textbg=1, graphicsbg=0;
    bool fullspeed_luau = false;
    bool calibrated_timing = true;
    bool unlimited_vram = false;
    std::size_t vram_kb = 16;
    std::map<std::string,std::string> env;
};

static ShellResolution ReadOrCreateShellResolution(const std::filesystem::path& fsRoot) {
    const auto config = fsRoot / ".shellrc";
    if (!std::filesystem::exists(config)) {
        std::ofstream out(config);
        if (out) out << "# shell settings. saving this file runs it, so does 'source .shellrc'\n# one command per line, lines starting with # are skipped. some ideas:\n# set PROMPT $DIR $\n# set STATUS my computer\n# set TEXTCOLOUR 0x30\n# alias ll list /bin\n# alias again run game.lua\n";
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
        if(key=="PROMPT"||key=="STATUS"||key=="PATH"){std::string tail;std::getline(words,tail);resolution.env[key]=value+tail;continue;}
        if (key == "TEXTCOLOUR" || key == "TEXTBG" || key == "GRAPHICSBG") {
            try {
                std::size_t used=0; int colour=std::stoi(value,&used,0);
                if (used!=value.size() || colour<0 || colour>255) throw std::out_of_range("palette");
                (key=="TEXTCOLOUR" ? resolution.textcolour : key=="TEXTBG" ? resolution.textbg : resolution.graphicsbg)=static_cast<std::uint8_t>(colour);
            } catch (...) { std::cerr << "Ignoring invalid palette index " << value << '\n'; }
            continue;
        }
        if (key == "FULLSPEED") {
            // Legacy option intentionally retired; it must not override Turbo or device pacing.
            continue;
        }
        if(key=="CPU_TIMING"){
            if(value=="calibrated"||value=="logical")resolution.calibrated_timing=value=="calibrated";
            else std::cerr<<"Ignoring invalid CPU_TIMING "<<value<<'\n';
            continue;
        }
        if (key == "FULLSPEED_LUAU") {
            bool& enabled = resolution.fullspeed_luau;
            if (value == "1" || value == "on" || value == "true") enabled = true;
            else if (value == "0" || value == "off" || value == "false") enabled = false;
            else std::cerr << "Ignoring invalid .shellrc " << key << ": " << value << '\n';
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
    rt.draw_scratch.clear();
    rt.textures.clear();
    rt.sprites.clear();
    rt.next_texture_id = 1;
    rt.next_sprite_id = 1;
    rt.render = RenderState{};
    rt.script_name.clear();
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
    LockRuntimeAudio(rt);
    rt.audio = AudioState{};
    UnlockRuntimeAudio(rt);
    rt.script_thread = nullptr;
    rt.script_thread_ref = LUA_NOREF;
    rt.script_cpu = {};
    rt.timing_profiles.clear();
    rt.active_cpu = nullptr;
    rt.active_thread = nullptr;
    rt.last_host_event_pump_ns = 0;
    rt.deferred_keyboard_events.clear();
    rt.interrupt_samples = 0;
    rt.stop_script_requested = false;
    rt.stop_script_message.clear();

    rt.extra_vram_bytes = 0;
    // Keep the shell/user-selected turbo across program changes.
    rt.frame_index = 0;
    rt.upload_pixels_left = 0;
    DropTerminalOverlay(rt);
    if (rt.framebuf) SDL_DestroyTexture(rt.framebuf);
    if (rt.renderer) SDL_DestroyRenderer(rt.renderer);
    if (rt.window) SDL_DestroyWindow(rt.window);
    rt.framebuf=nullptr; rt.renderer=nullptr; rt.window=nullptr;
    rt.graphics_requested=false;
    rt.render.textcolour=rt.shell_textcolour;
    rt.render.textbg=rt.shell_textbg;
    rt.render.graphicsbg=rt.shell_graphicsbg;
    rt.input_waiter=nullptr;rt.input_reply_ready=false;rt.input_reply.clear();
    if(!rt.terminal.editing)rt.terminal.prompt="shell:"+rt.fs_dir+">";
    rt.terminal.changed();

}

static void StopActiveScript(Runtime& rt, const std::string& reason = {}) {
    if (reason == "stopped") {
        if(rt.L)std::cout << "ended program '" << rt.script_name << "'\n";
    } else if (!reason.empty()) {
        std::cerr << reason << "\n";
    }
    if (rt.L) {
        lua_close(rt.L);
    }
    rt.L = nullptr;
    // Lua registry references, textures, sprites, callbacks, tasks, audio, and
    // framebuffer state are all owned by the script that just stopped.
    ResetRuntime(rt);
#if defined(__GLIBC__)
    // Return unused allocator pages after a large cartridge has been closed.
    malloc_trim(0);
#endif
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
        rt.script_cpu = {};
        rt.active_cpu = nullptr;
        rt.active_thread = nullptr;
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
    SDL_Window* window=rt.window?rt.window:rt.terminalDisplay.window;
    if(window) SDL_SetWindowFullscreen(window,enable);
}

static void PushArguments(lua_State* L, const std::vector<std::string>& args) {
    lua_createtable(L, static_cast<int>(args.size()), 0);
    for (std::size_t i = 0; i < args.size(); ++i) {
        lua_pushstring(L, args[i].c_str());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    lua_setglobal(L, "arguments");
}

// Resume one host quantum; logical/explicit yields block until the next tick.
// Explicit waits return the measured elapsed wall time.
static int ResumeScheduled(Runtime& rt, lua_State* thread, CpuSchedule& cpu, int nargs = 0) {
    const auto now = SDL_GetTicksNS();
    if (cpu.waiting) {
        if (cpu.return_elapsed) {
            lua_pushnumber(thread, static_cast<double>(now - cpu.wait_start_ns) / 1e9);
            ++nargs;
        }
        cpu.waiting = false;
        cpu.return_elapsed = false;
    }
    if(rt.input_waiter==thread && rt.input_reply_ready) {
        lua_pushlstring(thread,rt.input_reply.data(),rt.input_reply.size());
        lua_pushstring(thread,"local"); nargs+=2;
        rt.input_waiter=nullptr;rt.input_reply_ready=false;rt.input_reply.clear();
        rt.terminal.prompt="shell:"+rt.fs_dir+">";rt.terminal.changed();
    }
    cpu.begin_slice(now,rt.frame_index,rt.calibrated_timing&&!rt.fullspeed_luau);
    rt.interrupt_samples = 0;
    rt.active_thread = thread;
    rt.active_cpu = &cpu;
    const int status = lua_resume(thread, nullptr, nargs);
    cpu.finish_resume(rt.frame_index);
    rt.active_cpu = nullptr;
    rt.active_thread = nullptr;
    return status;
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
    rt.render.textbg=0; // default transparent program text overlay; shell colour restored on stop
    rt.L = luaL_newstate();
    if (!rt.L) return false;
    // Bound automatic GC growth more closely for large cartridges, without
    // forcing full collections or imposing a new guest-visible memory cap.
    lua_gc(rt.L,LUA_GCSETGOAL,150);
    rt.script_name=path.filename().string();
    rt.tasks.reserve(7); // keep active task CPU pointers stable during spawn/delay
    RegisterBindings(rt);
    PushArguments(rt.L, args);
    // Run the script on a private scheduler thread so wait() can yield safely.
    rt.script_thread = lua_newthread(rt.L);
    rt.script_thread_ref = lua_ref(rt.L, -1);  // keep alive in registry
    lua_pop(rt.L, 1);                          // pop thread
    rt.script_cpu = {};
    rt.active_cpu = nullptr;
    rt.active_thread = nullptr;

    Luau::CompileOptions opts;
    std::string bytecode;
    try {
        rt.timing_profiles.clear();
        rt.timing_profiles.setTurbo(rt.turbo);
        bytecode = Luau::compile(rt.fullspeed_luau ? code : InstrumentCommodieselCycles(code,rt.timing_for_compile()), opts);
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

    // The first resume takes place in the regular scheduler, not the shell command.
    return true;
}

static bool OpenGraphics(Runtime& rt) {
    if(rt.window) return true;
    const SDL_Point initialWindowSize = DefaultWindowSize(rt);
    rt.window = SDL_CreateWindow("Commodiesel - Graphics", initialWindowSize.x, initialWindowSize.y,
                                 SDL_WINDOW_RESIZABLE);
    if (!rt.window) {
        std::cerr << "SDL window failed: " << SDL_GetError() << "\n";
        return false;
    }
    rt.renderer = SDL_CreateRenderer(rt.window, nullptr);
    if (!rt.renderer) {
        std::cerr << "SDL renderer accel failed, retrying software: " << SDL_GetError() << "\n";
        rt.renderer = SDL_CreateRenderer(rt.window, "software");
    }
    if (!rt.renderer) {
        std::cerr << "SDL renderer failed: " << SDL_GetError() << "\n";
        SDL_DestroyWindow(rt.window); rt.window=nullptr;
        return false;
    }
    // The emulated display cap is controlled by the resolution formula, never VSync.
    SDL_SetRenderVSync(rt.renderer, 0);
    rt.framebuf = SDL_CreateTexture(rt.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, rt.fb_width,
                                    rt.fb_height);
    if (rt.framebuf) SDL_SetTextureScaleMode(rt.framebuf, SDL_SCALEMODE_NEAREST);
    if (!rt.framebuf) {
        std::cerr << "SDL texture failed: " << SDL_GetError() << "\n";
        SDL_DestroyRenderer(rt.renderer); SDL_DestroyWindow(rt.window); rt.renderer=nullptr; rt.window=nullptr;
        return false;
    }

    return true;
}

static void ShellLoop(Runtime& rt) {
    struct InputState {
        std::queue<std::string> cmdQueue;
        std::mutex qmtx;
        std::atomic<bool> input_done{false};
    };
    auto inputState = std::make_shared<InputState>();
    // Match the documented Commodiesel 60 Hz script/CPU frame scheduler.
    constexpr double kShellTickSeconds = 1.0 / kSchedulerHz;
    const Uint64 perfFreq = SDL_GetPerformanceFrequency();
    const Uint64 tickCounts = perfFreq >= kSchedulerHz ? (perfFreq + kSchedulerHz - 1) / kSchedulerHz : 1ULL;
    Uint64 nextTick = SDL_GetPerformanceCounter();

    // User-requested *display* cap: FPS = 60 / ceil((width * height) / 2048).
    // This is separate from SKILL.md's 2048 changed-texture-pixel upload budget
    // and does not slow Lua scheduling.
    const Uint64 framebufferPixels = static_cast<Uint64>(rt.fb_width) * static_cast<Uint64>(rt.fb_height);
    const Uint64 resolutionSteps = (framebufferPixels + 2047ULL) / 2048ULL;
    const Uint64 renderTickCounts = tickCounts * (resolutionSteps > 0 ? resolutionSteps : 1ULL);
    Uint64 nextRender = nextTick;
    std::size_t schedulerCursor = 0; // slot 0 = main, other slots = workers
    const bool autoExitOnStdinClose = ReadEnvironmentVariable("AUTO_EXIT_ON_STDIN_CLOSE").has_value();

    // Optional one-shot auto-run via environment variable RUN_SCRIPT (value = filename plus optional args)
    if (const auto autoRun = ReadEnvironmentVariable("RUN_SCRIPT")) {
        std::lock_guard<std::mutex> lk(inputState->qmtx);
        inputState->cmdQueue.push(std::string("run ") + *autoRun);
    }
    PrintBanner();

    // Retain opt-in stdio for automated tests; default app is fully graphical.
    if(rt.headless_console) {
        std::thread inputThread([state=inputState] {
            std::string line;
            while(std::getline(std::cin,line)) { std::lock_guard<std::mutex> lk(state->qmtx); state->cmdQueue.push(line); }
            state->input_done=true;
        });
        inputThread.detach();
    }
    std::optional<std::filesystem::path> editPath;
    std::vector<std::string> editLines;
    int blankStreak=0;
    std::optional<std::pair<std::filesystem::path,std::string>> pendingMake;
    std::string pendingMakeName;
    std::map<std::string,std::string> aliases;

    while (rt.running) {
        try {
        // Keep display, explicit waits and task scheduling at 60 Hz in both speed modes.
        Uint64 nowPc = SDL_GetPerformanceCounter();
        if (nowPc < nextTick) {
            // Sleep to the next deadline instead of burning a core in Delay(0).
            // Recheck on early wake, preserving the nominal 60Hz scheduler.
            do {
                const Uint64 remainCounts=nextTick-nowPc;
                const Uint64 ns=static_cast<Uint64>(static_cast<double>(remainCounts)*1e9/static_cast<double>(perfFreq));
                SDL_DelayNS(std::max<Uint64>(1,ns));
                nowPc=SDL_GetPerformanceCounter();
            } while(nowPc<nextTick);
        }
        Uint64 frameStartPc = SDL_GetPerformanceCounter();
        nextTick += tickCounts;
        if (frameStartPc >= nextTick) {
            // Never manufacture catch-up CPU ticks after a long host stall.
            nextTick = frameStartPc + tickCounts;
        }

        PumpEvents(rt);
        if (!rt.running) break;
        if(rt.terminal.editing&&!rt.headless_console&&editPath){
            auto& ed=rt.terminal.editor;using A=TerminalEditor::Action;auto action=ed.action;ed.action=A::none;
            if(action==A::save||action==A::saveQuit){if(SaveShellFile(rt,*editPath,ed.text)){ed.original=ed.text;ed.confirm=false;ed.error.clear();if(action==A::saveQuit)action=A::discard;}
                else{ed.error="failed to save";ed.confirm=false;action=A::none;rt.terminal.changed();}}
            if(action==A::discard){editPath.reset();rt.terminal.editing=false;ed.open("");rt.terminal.changed();}
            if(action!=A::none)rt.terminal.changed();
        }
        if(!rt.terminal.editing && !rt.input_waiter) {
            std::string prompt=pendingMake?"overwrite? (y/n)":ShellExpand(rt,rt.shell_env.count("PROMPT")?rt.shell_env.at("PROMPT"):"shell:$DIR>");
            if(rt.terminal.prompt!=prompt){rt.terminal.prompt=std::move(prompt);rt.terminal.changed();}
        }
        DrawTerminal(rt);
        if(rt.L && rt.graphics_requested && !rt.window && !rt.stop_script_requested) {
            if(!OpenGraphics(rt)) StopActiveScript(rt,"unable to open graphics display");
            nextRender=SDL_GetPerformanceCounter();
        }
        // SKILL.md: 2048 changed texture pixels per 60Hz CPU tick.
        // Rendering only every N ticks must not reduce upload throughput;
        // accumulate that allowance for the next displayed frame.
        const int uploadCapacity = static_cast<int>(resolutionSteps * 2048ULL);
        rt.upload_pixels_left = (rt.upload_pixels_left + 2048 < uploadCapacity)
                                    ? (rt.upload_pixels_left + 2048) : uploadCapacity;
        const Uint64 renderNow = SDL_GetPerformanceCounter();
        if (rt.window && renderNow >= nextRender) {
            RenderFrame(rt);
            rt.upload_pixels_left = 0;
            // Don't catch up with a burst of frames after an expensive update.
            nextRender = renderNow + (renderTickCounts > 0 ? renderTickCounts : 1ULL);
        }
        ++rt.frame_index;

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
        bool haveLine=false;
        if(rt.input_waiter && rt.input_reply_ready) { /* retain subsequent commands until reply consumed */ }
        else if(!rt.terminal.commands.empty()) {
            line=std::move(rt.terminal.commands.front());rt.terminal.commands.pop_front();haveLine=true;
        } else {
            std::lock_guard<std::mutex> lk(inputState->qmtx);
            if (!inputState->cmdQueue.empty()) {
                line=std::move(inputState->cmdQueue.front());inputState->cmdQueue.pop();haveLine=true;
            }
        }
        if(!haveLine && autoExitOnStdinClose && inputState->input_done && !rt.L) rt.running=false;
        if(haveLine && rt.input_waiter) {
            rt.input_reply=std::move(line);rt.input_reply_ready=true;haveLine=false;
        }

        // Work-conserving round robin inside the current 60 Hz tick. The
        // cursor survives tick boundaries so a busy main script cannot starve
        // the last workers. Only start new quanta while host time remains.
        std::size_t idleSlots = 0;
        while (rt.L && rt.running && !rt.stop_script_requested &&
               SDL_GetPerformanceCounter() < nextTick) {
            const std::size_t slots = 1 + rt.tasks.size();
            if (idleSlots >= slots) {
                // If all otherwise-runnable threads are only waiting for
                // their sub-tick execution pacing deadlines, sleep until the
                // earliest one rather than wasting the entire 60 Hz tick.
                const Uint64 now=SDL_GetTicksNS();
                Uint64 earliest=0;
                auto consider=[&](lua_State* thread,const CpuSchedule& cpu){
                    if(!thread||(rt.input_waiter==thread&&!rt.input_reply_ready))return;
                    const auto deadline=cpu.pacing_deadline(now,rt.frame_index);
                    if(deadline&&(!earliest||deadline<earliest))earliest=deadline;
                };
                consider(rt.script_thread,rt.script_cpu);
                for(const auto& task:rt.tasks)if(!task.cancelled)consider(task.thread,task.cpu);
                if(!earliest)break;
                const auto pc=SDL_GetPerformanceCounter();
                if(pc>=nextTick)break;
                const Uint64 remainingNs=static_cast<Uint64>(double(nextTick-pc)*1e9/double(perfFreq));
                if(earliest>now&&earliest-now>=remainingNs)break;
                if(earliest>now)SDL_DelayPrecise(earliest-now);
                idleSlots=0;
                continue;
            }
            schedulerCursor %= slots;
            const std::size_t slot = schedulerCursor;
            schedulerCursor = (slot + 1) % slots;
            const auto now = SDL_GetTicksNS();
            if (slot == 0) {
                if (!rt.script_thread || (!rt.script_cpu.ready(now, rt.frame_index) || (rt.input_waiter==rt.script_thread && !rt.input_reply_ready))) {
                    ++idleSlots;
                    continue;
                }
                idleSlots = 0;
                const int status = ResumeScheduled(rt, rt.script_thread, rt.script_cpu);
                if (status == LUA_OK) {
                    if (rt.script_thread_ref != LUA_NOREF) lua_unref(rt.L, rt.script_thread_ref);
                    rt.script_thread_ref = LUA_NOREF;
                    rt.script_thread = nullptr;
                    rt.script_cpu = {};
                } else if (status != LUA_YIELD && !rt.stop_script_requested) {
                    PrintLuaError(rt.script_thread, "script runtime error (non-string)", true);
                    StopActiveScript(rt);
                }
                continue;
            }

            const std::size_t i = slot - 1;
            // Erasing a slot shifts its successor into the same position.
            auto removeTask = [&]() {
                if(rt.input_waiter==rt.tasks[i].thread) {rt.input_waiter=nullptr;rt.input_reply_ready=false;rt.input_reply.clear();rt.terminal.prompt="shell:"+rt.fs_dir+">";rt.terminal.changed();}
                lua_unref(rt.L, rt.tasks[i].ref);
                rt.tasks.erase(rt.tasks.begin() + static_cast<std::ptrdiff_t>(i));
                schedulerCursor = slot % (1 + rt.tasks.size());
                idleSlots = 0;
            };
            if (rt.tasks[i].cancelled) {
                removeTask();
                continue;
            }
            if (!rt.tasks[i].cpu.ready(now, rt.frame_index) || (rt.input_waiter==rt.tasks[i].thread && !rt.input_reply_ready)) {
                ++idleSlots;
                continue;
            }
            idleSlots = 0;
            lua_State* thr = rt.tasks[i].thread;
            const int status = ResumeScheduled(rt, thr, rt.tasks[i].cpu);
            if (status == LUA_OK || rt.tasks[i].cancelled) {
                removeTask();
            } else if (status != LUA_YIELD && !rt.stop_script_requested) {
                const char* err = lua_tostring(thr, -1);
                rt.stop_script_requested = true;
                rt.stop_script_message = std::string("Error occured at runtime: ") + (err ? err : "task runtime error (non-string)");
            }
            // A resume can append tasks; the next iteration recomputes slots.
        }
        if (rt.stop_script_requested && rt.L) {
            StopActiveScript(rt, rt.stop_script_message);
        }

        // A returned script with no live resources has ended. Static graphics and
        // event listeners remain active just as they did in the previous runtime.
        if(rt.L && !rt.script_thread && rt.tasks.empty() && rt.control_callbacks.empty() && rt.gpio_callbacks.empty() &&
           std::none_of(rt.sprites.begin(),rt.sprites.end(),[](const auto& sp){return sp && sp->id!=0;}) &&
           std::none_of(rt.textures.begin(),rt.textures.end(),[](const auto& tex){return tex && tex->id!=0;})) StopActiveScript(rt);
        if(haveLine && editPath && rt.headless_console) {
            if(line.empty())++blankStreak;else blankStreak=0;
            editLines.push_back(line);
            if(blankStreak>=3) {
                editLines.resize(editLines.size()-3);std::string contents;
                for(std::size_t i=0;i<editLines.size();++i){if(i)contents+='\n';contents+=editLines[i];}
                std::cout<<(SaveShellFile(rt,*editPath,contents)?"saved\n":"failed to save\n");
                editPath.reset();editLines.clear();blankStreak=0;rt.terminal.editing=false;
                rt.terminal.prompt="shell:"+rt.fs_dir+">";rt.terminal.changed();
            }
            continue;
        }
        // No command to process this tick; keep rendering and continue
        if (!haveLine || (line.empty()&&!pendingMake)) continue;

        if(pendingMake){if(line=="y"||line=="yes"||line=="Y"||line=="YES"){if(SaveShellFile(rt,pendingMake->first,pendingMake->second))std::cout<<"created file: '"<<pendingMakeName<<"'\n";else std::cout<<"error: write failed\n";}else std::cout<<"cancelled\n";pendingMake.reset();continue;}
        std::istringstream first(line);std::string cmd;first>>cmd;
        for(int depth=0;depth<8&&aliases.count(cmd);++depth){std::string rest;std::getline(first,rest);line=aliases.at(cmd)+rest;first=std::istringstream(line);first>>cmd;}
        if(cmd!="set"&&cmd!="alias"&&cmd!="make")line=ShellExpand(rt,line);
        std::istringstream iss(line);iss>>cmd;
        if(TerminalModel::asciiLower(cmd)=="echo")cmd="echo";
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
            std::cout << "set -// set shell variable [name value]\n";
            std::cout << "unset -// remove shell variable [name]\nsource -// execute commands in a file [filename]\nalias -// set a command shortcut [name command]\nunalias -// remove a shortcut [name]\nwhich -// locate command [name]\nmkdir -// create folder [name]\ncd -// change directory [folder]\n";
            std::cout << "turbo -// 1000 units per level per thread [1..600]\n";
            std::cout << "fullspeed_luau -// remove logical CPU limit, keep responsive host scheduling [on|off|toggle] (next program)\n";
            std::cout << "scale -// set integer window scale [1..20]\n";
            std::cout << "fullscreen -// set fullscreen [on|off|toggle]\n";
            std::cout<<"your commands:\n";for(auto& [k,v]:aliases)std::cout<<k<<" -// "<<v<<"\n";
            std::istringstream paths(rt.shell_env.count("PATH")?rt.shell_env.at("PATH"):"/bin");std::string folder;
            while(std::getline(paths,folder,':')){auto p=ShellPath(rt,folder);std::error_code ec;if(!p||!std::filesystem::is_directory(*p,ec))continue;for(std::filesystem::directory_iterator it(*p,ec),last;!ec&&it!=last;it.increment(ec))if(it->path().extension()==".lua")std::cout<<it->path().stem().string()<<"\n";}

        } else if (cmd == "echo") {
            std::string rest;
            std::getline(iss >> std::ws, rest);
            std::cout << TerminalModel::asciiLower(rest) << "\n";

        } else if (cmd == "list") {
            const std::string folder=ReadShellPathArgument(iss);auto path=ShellPath(rt,folder.empty()?".":folder);std::error_code ec;
            std::vector<std::string> names;
            if(!path||!std::filesystem::is_directory(*path,ec)){std::cout<<"error: folder '"<<folder<<"' does not exist\n";continue;}
            for(std::filesystem::directory_iterator it(*path,ec),last;!ec&&it!=last;it.increment(ec)){auto name=it->path().filename().string();if(it->is_directory(ec))name+='/';names.push_back(name);}
            std::sort(names.begin(),names.end());for(std::size_t i=0;i<names.size();++i){if(i)std::cout<<"    ";std::cout<<names[i];}std::cout<<"\n";
        } else if(cmd=="mkdir"||cmd=="cd"){
            std::string name;iss>>name;auto path=ShellPath(rt,name.empty()&&cmd=="cd"?"/":name);std::error_code ec;
            if(!path){std::cout<<"error: invalid path\n";continue;}
            if(cmd=="mkdir"){if(!std::filesystem::create_directory(*path,ec))std::cout<<"error: could not create folder\n";}
            else if(std::filesystem::is_directory(*path,ec)){auto rel=std::filesystem::relative(*path,rt.fs_root,ec).generic_string();if(!ec)rt.fs_dir=rel=="."?"/":"/"+rel;}
            else std::cout<<"error: folder not found\n";

        } else if (cmd == "cls") {
            rt.terminal.clear();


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
            const auto path = ShellPath(rt, fname);
            if(!path){std::cout<<"error: invalid path\n";continue;}
            if(std::filesystem::exists(*path)){pendingMake=std::make_pair(*path,contents);pendingMakeName=fname;std::cout<<"file already exists, overwrite? (y/n)\n";continue;}
            if(SaveShellFile(rt,*path,contents)){
                if(contents.empty())std::cout<<"file contents not set. you can edit the blank file using the 'edit' command\n";
                std::cout<<"created file: '"<<fname<<"'\n";
            }else std::cout<<"error: invalid path or write failed\n";

        } else if (cmd == "del" || cmd == "delete") {
            std::string fname;
            iss >> fname;
            if (fname.empty()) {
                std::cout << "error: filename not set\n";
                continue;
            }
            const auto path = ShellPath(rt, fname);
            std::error_code ec;
            if (path && std::filesystem::remove(*path, ec)) {
                FileMetadata::removed(rt.fs_root,*path);std::cout << "deleted " << fname << "\n";
            } else {
                std::cout << "could not delete (missing?)\n";
            }

        } else if (cmd == "edit") {
            const std::string fname = ReadShellPathArgument(iss);
            if (fname.empty()) {
                std::cout << "error: filename not set\n";
                continue;
            }
            std::string existing;const auto path=ShellPath(rt,fname);
            if(!path||!ReadTextFile(*path,existing)){std::cout<<"error: file '"<<fname<<"' does not exist\n";continue;}
            editPath=*path;rt.terminal.editing=true;rt.terminal.editor.open(existing);rt.terminal.changed();
            if(rt.headless_console){std::cout<<existing<<"\nEnter replacement text; finish with three consecutive blank lines.\n";editLines.clear();blankStreak=0;rt.terminal.prompt="edit>";}
        } else if (cmd == "read") {
            const std::string fname = ReadShellPathArgument(iss);
            if (fname.empty()) {
                std::cout << "error: filename not set\n";
                continue;
            }
            std::string contents;
            const auto path = ShellPath(rt, fname);
            if (path && ReadTextFile(*path, contents)) {
                std::cout << "creator: admin\ncreation: " << FileMetadata::creation(rt.fs_root,*path) << "\n" << contents << (contents.empty()||contents.back()!='\n'?"\n":"");
            } else {
                std::cout << "error: file '" << fname << "' does not exist\n";
            }

        } else if (cmd == "stop") {
            if (rt.L || rt.script_thread || !rt.tasks.empty()) {
                const auto name=rt.script_name;
                StopActiveScript(rt);
                std::cout << "ended program '"<<name<<"'\n";
            } else {
                std::cout << "error: nothing running\n";
            }

        } else if (cmd == "run") {
            std::string fname;
            iss >> fname;
            std::vector<std::string> args;
            std::string arg;
            while (iss >> arg) args.push_back(arg);
            if (fname.empty()) {
                std::cout << "error: filename not set\n";
                continue;
            }
            if(rt.L){std::cout<<"error: program '"<<rt.script_name<<"' is running, stop it first\n";continue;}
            try {
                const auto path = ShellPath(rt, fname);
                std::error_code ec;
                if (!path || !std::filesystem::is_regular_file(*path,ec)) {
                    std::cout << "error: file '"<<fname<<"' does not exist\n";
                    continue;
                }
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

        } else if(cmd=="which"){
            std::string name;iss>>name;bool found=false;
            if(auto it=aliases.find(name);it!=aliases.end()){std::cout<<it->second<<"\n";found=true;}
            else {const std::string builtins=" help echo list cls make del delete edit read stop run set unset source alias unalias which mkdir cd turbo fullspeed fullspeed_luau scale fullscreen quit exit ";if(!name.empty()&&builtins.find(" "+name+" ")!=std::string::npos){std::cout<<"builtin: "<<name<<"\n";found=true;}}
            if(!found){std::istringstream paths(rt.shell_env.count("PATH")?rt.shell_env.at("PATH"):"/bin");std::string folder;while(std::getline(paths,folder,':')){auto p=ShellPath(rt,folder+"/"+name+".lua");if(p&&std::filesystem::is_regular_file(*p)){std::cout<<folder<<"/"<<name<<".lua\n";found=true;break;}}}
            if(!found)std::cout<<"error: command not found\n";
        } else if(cmd=="source"){
            std::string name,contents;iss>>name;auto path=ShellPath(rt,name);if(path&&ReadTextFile(*path,contents))QueueSource(rt,contents);else std::cout<<"error: file not found\n";
        } else if(cmd=="alias"||cmd=="unalias"){
            std::string name,value;iss>>name;std::getline(iss>>std::ws,value);
            if(cmd=="unalias")aliases.erase(name);else if(name.empty()){for(auto& [k,v]:aliases)std::cout<<k<<" "<<v<<"\n";}
            else if(!value.empty()&&aliases.size()<64){static const std::string builtins=" help echo list cls make del delete edit read stop run set unset source alias unalias which mkdir cd turbo fullspeed fullspeed_luau scale fullscreen quit exit ";if(builtins.find(" "+name+" ")==std::string::npos)aliases[name]=value;else std::cout<<"error: cannot replace builtin command\n";}
        } else if (cmd == "set" || cmd=="unset") {
            std::string key,value;iss>>key;std::getline(iss>>std::ws,value);
            for(char& c:key)c=static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if(key.empty()){for(const auto& [k,v]:rt.shell_env)std::cout<<k<<"="<<v<<"\n";continue;}
            if(key=="CPU_TIMING"){
                if(rt.L){std::cout<<"stop the current program before changing CPU_TIMING\n";continue;}
                if(cmd=="unset")value="calibrated";
                if(value!="calibrated"&&value!="logical"){std::cout<<"usage: set CPU_TIMING calibrated|logical\n";continue;}
                rt.calibrated_timing=value=="calibrated";rt.shell_env[key]=value;
                std::cout<<"CPU_TIMING="<<value<<'\n';continue;
            }
            if(cmd=="unset"){rt.shell_env.erase(key);if(key=="STATUS")rt.terminal.status.clear();if(key=="TEXTCOLOUR")value="0";else if(key=="TEXTBG")value="1";else if(key=="GRAPHICSBG")value="0";else {rt.terminal.changed();continue;}}
            if(key=="TEXTCOLOUR"||key=="TEXTBG"||key=="GRAPHICSBG") {
                try {std::size_t used=0;int v=std::stoi(value,&used,0);
                    if(used!=value.size()||v<0||v>255)throw std::out_of_range("palette");
                    auto colour=static_cast<std::uint8_t>(v);
                    if(key=="TEXTCOLOUR"){rt.shell_textcolour=colour;rt.render.textcolour=colour;}
                    else if(key=="TEXTBG"){rt.shell_textbg=colour;rt.render.textbg=colour;}
                    else {rt.shell_graphicsbg=colour;rt.render.graphicsbg=colour;}
                    rt.shell_env[key]=value;rt.terminal.changed();
                }catch(...){std::cout<<"error: expected palette index 0..255\n";}
            } else if(key=="RESOLUTION"||key=="VRAM"||key=="FULLSPEED_LUAU") {rt.shell_env[key]=value;std::cout<<"emulator configuration applies on restart\n";}
            else if(key.size()<=64&&value.size()<=1000&&(rt.shell_env.count(key)||rt.shell_env.size()<64)){rt.shell_env[key]=value;if(key=="STATUS")rt.terminal.status=ShellExpand(rt,value);rt.terminal.changed();}
            else std::cout<<"error: invalid shell variable\n";
        } else if (cmd == "turbo") {
            int speed = 0;
            if (!(iss >> speed) || speed < kTurboMin || speed > kTurboMax) {
                std::cout << "usage: turbo <1..600> (default 20)\n";
            } else {
                rt.select_turbo(speed);
                std::cout << "turbo=" << speed;
                if (rt.fullspeed_luau) std::cout << " (logical CPU limit disabled)";
                std::cout << "\n";
            }

        } else if (cmd == "fullspeed") {
            std::cout << "function fullspeed was removed; use turbo to select CPU speed\n";
        } else if (cmd == "fullspeed_luau") {
            bool& enabled = rt.fullspeed_luau;
            std::string mode;
            iss >> mode;
            if (mode.empty()) {
                std::cout << cmd << '=' << (enabled ? "on" : "off") << '\n';
            } else if (mode != "on" && mode != "off" && mode != "toggle") {
                std::cout << "usage: " << cmd << " [on|off|toggle]\n";
            } else if (cmd == "fullspeed_luau" && rt.L) {
                std::cout << "stop the current program before changing Luau instrumentation\n";
            } else {
                enabled = mode == "toggle" ? !enabled : mode == "on";
                std::cout << cmd << '=' << (enabled ? "on" : "off") << '\n';
            }

        } else if (cmd == "scale") {
            int scale = 0;
            if (!(iss >> scale)) {
                std::cout << "usage: scale <1..20>\n";
            } else {
                ApplyWindowScale(rt, scale);
                std::cout << "scale set to " << rt.window_scale << "\n";
            }

        } else if (cmd == "fullscreen") {
            std::string mode;
            iss >> mode;
            if (mode.empty()) mode = "toggle";
            bool enable = false;
            bool valid = true;
            SDL_Window* target=rt.window?rt.window:rt.terminalDisplay.window;
            const bool isFs = target && ((SDL_GetWindowFlags(target) & SDL_WINDOW_FULLSCREEN) != 0);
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

        } else {
            bool found=false;std::istringstream paths(rt.shell_env.count("PATH")?rt.shell_env.at("PATH"):"/bin");std::string folder;
            while(std::getline(paths,folder,':')){auto p=ShellPath(rt,folder+"/"+cmd+".lua");if(p&&std::filesystem::is_regular_file(*p)){std::vector<std::string> args;std::string arg;while(iss>>arg)args.push_back(arg);if(rt.L)std::cout<<"error: a program is running, stop it first\n";else RunScript(rt,*p,args);found=true;break;}}
            if(!found)std::cout<<"error: '"<<cmd<<"' command not found\n";
        }
        } catch (const std::exception& exception) {
            ContainHostException(rt, exception.what());
            nextTick = SDL_GetPerformanceCounter() + tickCounts;

        } catch (...) {
            ContainHostException(rt, "unknown native failure");
            nextTick = SDL_GetPerformanceCounter() + tickCounts;

        }
    }
}

static int RunApplication() {
    SDL_SetMainReady();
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
    rt.fullspeed_luau = configuredResolution.fullspeed_luau;
    rt.calibrated_timing = configuredResolution.calibrated_timing;
    rt.shell_env["CPU_TIMING"]=rt.calibrated_timing?"calibrated":"logical";
    rt.unlimited_vram = configuredResolution.unlimited_vram;
    rt.base_vram_bytes = configuredResolution.vram_kb * 1024;
    for(const auto& [k,v]:configuredResolution.env)rt.shell_env[k]=v;
    if(rt.shell_env.count("STATUS"))rt.terminal.status=ShellExpand(rt,rt.shell_env.at("STATUS"));
    rt.shell_textcolour=configuredResolution.textcolour;
    rt.shell_textbg=configuredResolution.textbg;
    rt.shell_graphicsbg=configuredResolution.graphicsbg;
    rt.render.textcolour=rt.shell_textcolour;
    rt.render.textbg=rt.shell_textbg;
    rt.render.graphicsbg=rt.shell_graphicsbg;
    rt.headless_console=ReadEnvironmentVariable("COMMO_STDIO").has_value() || ReadEnvironmentVariable("AUTO_EXIT_ON_STDIN_CLOSE").has_value();
    if (!rt.headless_console && !OpenTerminal(rt)) {
        SDL_Log("Could not create console: %s",SDL_GetError()); SDL_Quit(); return 1;
    }
    // Redirect existing shell and host diagnostics into the graphical console.
    auto* savedOut=std::cout.rdbuf(); auto* savedErr=std::cerr.rdbuf();
    TerminalStream out(rt.terminal,rt.headless_console?savedOut:nullptr), err(rt.terminal,rt.headless_console?savedErr:nullptr,0xffff7070u);
    std::cout.rdbuf(&out);std::cerr.rdbuf(&err);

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
    std::cout.rdbuf(savedOut);std::cerr.rdbuf(savedErr);
    CloseTerminal(rt);
    SDL_Quit();
    return 0;
}



#ifdef _WIN32
// A graphical-subsystem executable: launching it never creates a host console.
int WINAPI WinMain(HINSTANCE,HINSTANCE,LPSTR,int) { return RunApplication(); }
#else
int main(int,char**) { return RunApplication(); }
#endif
