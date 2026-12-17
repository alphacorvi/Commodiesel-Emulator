#include "bindings.hpp"
#include "cpu_instrument.hpp"
#include "file_utils.hpp"
#include "file_metadata.hpp"
#include "palette.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <limits>
#include <new>
#include <random>
#include <string>
#include <stdexcept>
#include <unordered_map>
#include <cctype>
#include <cstring>
#include "Luau/Compiler.h"

// minimal keycode enum to satisfy games that expect Roblox-like Enum.KeyCode
enum KeyCode {
    KC_W = 1,
    KC_A,
    KC_S,
    KC_D,
    KC_Q,
    KC_Up,
    KC_Down,
    KC_Left,
    KC_Right,
    KC_Tab,
    KC_Z,
    KC_X,
    KC_Space,
    KC_R,
    KC_Return,
    KC_KeypadEnter,
    KC_Backspace,
    // Append: preserve existing Enum.KeyCode numeric values.
    KC_T,
    KC_F,
    KC_G,
    KC_H,
    KC_E,
    KC_Escape,
    KC_L,
    KC_I,
    KC_K,
    KC_J,
    KC_U,
    KC_B,
    KC_C,
    KC_M,
    KC_N,
    KC_O,
    KC_P,
    KC_V,
    KC_Y,
};

namespace {
constexpr double kPitchScale = 0.79;  // Slightly lower than raw chip pitch for Commodiesel match.
constexpr double kMaxWaitSeconds = 24.0 * 60.0 * 60.0;
constexpr int kMaxFramebufferWidth = 4096;
constexpr int kMaxFramebufferHeight = 4096;
constexpr float kMaxSpriteCoordinate = 1000000.0f;
constexpr float kMaxSpriteScale = 4096.0f;
constexpr std::size_t kMaxStoredTextures = 16384;
constexpr std::size_t kMaxStoredSprites = 4096;
constexpr std::size_t kHardTaskLimit = 7; // 7 tasks + one main script = 8
struct SpriteHandle {
    Sprite* ptr;
    int id;
};

struct TextureHandle {
    Texture* ptr;
    int id;
};

Runtime* GetRuntime(lua_State* L) {
    return static_cast<Runtime*>(lua_callbacks(L)->userdata);
}

CpuSchedule* CurrentCpu(Runtime* rt, lua_State* L) {
    return rt->active_thread == L ? rt->active_cpu : nullptr;
}


std::optional<std::filesystem::path> ResolveRuntimePath(Runtime* rt, const std::string& requested) {
    if (!rt || requested.empty()) return std::nullopt;
    std::filesystem::path rel;
    if (!requested.empty() && requested.front() == '/') {
        rel = std::filesystem::path(requested.substr(1));
    } else {
        std::string base = rt->fs_dir;
        if (!base.empty() && base.front() == '/') base.erase(base.begin());
        rel = std::filesystem::path(base) / requested;
    }
    if (rel.empty()) rel = ".";
    return ResolvePathWithinRoot(rt->fs_root, rel);
}

int lua_readonly_newindex(lua_State* L) {
    luaL_error(L, "attempt to modify read-only enum");
    return 0;
}

void SetReadOnlyTable(lua_State* L) {
    lua_newtable(L);  // metatable
    lua_pushcfunction(L, lua_readonly_newindex, "readonly_newindex");
    lua_setfield(L, -2, "__newindex");
    lua_pushstring(L, "locked");
    lua_setfield(L, -2, "__metatable");
    lua_setmetatable(L, -2);
}

const char* KeyCodeName(int keyCode) {
    switch (keyCode) {
        case KC_W: return "W";
        case KC_A: return "A";
        case KC_S: return "S";
        case KC_D: return "D";
        case KC_Q: return "Q";
        case KC_Up: return "Up";
        case KC_Down: return "Down";
        case KC_Left: return "Left";
        case KC_Right: return "Right";
        case KC_Tab: return "Tab";
        case KC_Z: return "Z";
        case KC_X: return "X";
        case KC_Space: return "Space";
        case KC_R: return "R";
        case KC_Return: return "Return";
        case KC_KeypadEnter: return "KeypadEnter";
        case KC_Backspace: return "Backspace";
        case KC_T: return "T";
        case KC_F: return "F";
        case KC_G: return "G";
        case KC_H: return "H";
        case KC_E: return "E";
        case KC_Escape: return "Escape";
        case KC_L: return "L";
        case KC_I: return "I";
        case KC_K: return "K";
        case KC_J: return "J";
        case KC_U: return "U";
        case KC_B: return "B";
        case KC_C: return "C";
        case KC_M: return "M";
        case KC_N: return "N";
        case KC_O: return "O";
        case KC_P: return "P";
        case KC_V: return "V";
        case KC_Y: return "Y";
        default: return "Unknown";
    }
}

void PushEnumKeyCodeObject(lua_State* L, int keyCode) {
    // Registry cache: integer keycode -> enum object table.
    lua_getfield(L, LUA_REGISTRYINDEX, "__enum_keycode_by_id");
    if (lua_istable(L, -1)) {
        lua_rawgeti(L, -1, keyCode);
        if (!lua_isnil(L, -1)) {
            lua_remove(L, -2);  // drop cache table, keep enum object
            return;
        }
        lua_pop(L, 1);  // nil
    }
    lua_pop(L, 1);  // cache table or non-table
    // Fallback: resolve canonical Enum.KeyCode.<Name> object from globals when cache is unavailable.
    const char* keyName = KeyCodeName(keyCode);
    lua_getglobal(L, "Enum");
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "KeyCode");
        if (lua_istable(L, -1)) {
            lua_getfield(L, -1, keyName);
            if (!lua_isnil(L, -1)) {
                lua_remove(L, -2);  // KeyCode
                lua_remove(L, -2);  // Enum
                return;
            }
            lua_pop(L, 1);  // nil
        }
        lua_pop(L, 1);      // KeyCode or non-table
    }
    lua_pop(L, 1);          // Enum or non-table
    // Last-resort object; still provides Roblox-style .Name/.Value fields.
    lua_newtable(L);
    lua_pushstring(L, keyName);
    lua_setfield(L, -2, "Name");
    lua_pushinteger(L, keyCode);
    lua_setfield(L, -2, "Value");
    SetReadOnlyTable(L);
}

std::size_t VramCapacityBytes(const Runtime* rt) {
    return rt->base_vram_bytes + rt->extra_vram_bytes;
}

void RequestScriptStop(Runtime* rt, const std::string& reason) {
    if (!rt || !rt->L) return;
    if (rt->stop_script_requested) return;
    rt->stop_script_requested = true;
    rt->stop_script_message = reason;
}

bool IsFiniteVec2(const Vec2& value) {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

bool IsBoundedVec2(const Vec2& value, float limit) {
    return IsFiniteVec2(value) && std::abs(value.x) <= limit && std::abs(value.y) <= limit;
}

int PushVec2(lua_State* L, const Vec2& v) {
    // Return a proper Vector2 userdata so math metamethods (__add, __sub, etc.)
    // work when Lua code does `vec += Vector2.new(...)` or similar.
    auto* out = static_cast<Vec2*>(lua_newuserdata(L, sizeof(Vec2)));
    out->x = v.x;
    out->y = v.y;
    luaL_getmetatable(L, "Vector2MT");
    lua_setmetatable(L, -2);
    return 1;
}

bool IsVector2(lua_State* L, int idx) {
    if (lua_type(L, idx) == LUA_TUSERDATA) {
        if (lua_getmetatable(L, idx)) {
            luaL_getmetatable(L, "Vector2MT");
            bool eq = lua_rawequal(L, -1, -2);
            lua_pop(L, 2);
            return eq;
        }
    }
    return false;
}

Vec2 TableToVec2(lua_State* L, int idx) {
    if (IsVector2(L, idx)) {
        auto* v = static_cast<Vec2*>(lua_touserdata(L, idx));
        return *v;
    }
    Vec2 v{};
    lua_getfield(L, idx, "x");
    v.x = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);
    lua_getfield(L, idx, "y");
    v.y = static_cast<float>(lua_tonumber(L, -1));
    lua_pop(L, 1);
    return v;
}

int RawError(lua_State* L, const char* message) {
    lua_pushstring(L, message);
    lua_error(L);
    return 0;
}

template<class... Args> void PushFormatted(lua_State* L, const char* fmt, Args... args) {
    // The fixed error strings here are bounded, except user-supplied paths/notes.
    const int count = std::snprintf(nullptr,0,fmt,args...);
    if (count<0) { lua_pushstring(L,"error formatting message"); return; }
    std::string message(static_cast<std::size_t>(count)+1,'\0');
    std::snprintf(message.data(),message.size(),fmt,args...);
    lua_pushlstring(L,message.data(),static_cast<std::size_t>(count));
}

bool PaletteValue(lua_State* L, int idx, int& value) {
    if (lua_type(L, idx) != LUA_TNUMBER) return false;
    const double n = lua_tonumber(L, idx);
    if (!std::isfinite(n) || n < 0 || n > 255 || std::floor(n) != n) return false;
    value = static_cast<int>(n);
    return true;
}

bool ParseVec2Internal(lua_State* L, int idx, Vec2& out) {
    if (lua_istable(L, idx) || IsVector2(L, idx)) {
        out = TableToVec2(L, idx);
        return true;
    }
    return false;
}

int lua_load_source(lua_State* L) {
    size_t size = 0;
    if (lua_type(L, 1) != LUA_TSTRING) return RawError(L, "load expects a string of code");
    const char* source = lua_tolstring(L, 1, &size);
    // Match the observed guest load() limit in bytes, not Unicode code points.
    // Check the original source before instrumentation or compiler allocations.
    constexpr std::size_t kMaxLoadSourceBytes = 1'000'000;
    if (size > kMaxLoadSourceBytes) {
        lua_pushnil(L);
        lua_pushstring(L, "load source exceeds 1000000 byte limit");
        return 2;
    }
    const char* name = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "load";
    try {
        Luau::CompileOptions opts;
        auto bytecode = Luau::compile(GetRuntime(L)->fullspeed_luau ? std::string(source, size) : InstrumentCommodieselCycles(std::string(source, size),GetRuntime(L)->timing_for_compile()), opts);
        if (luau_load(L, name, bytecode.data(), bytecode.size(), 0) == 0) return 1;
        lua_pushnil(L);
        lua_insert(L, -2);
        return 2;
    } catch (const Luau::CompileError& error) {
        lua_pushnil(L);
        lua_pushstring(L, error.what());
        return 2;
    }
}

int lua_require_fs(lua_State* L) {
    auto* rt = GetRuntime(L);
    const char* rawName = luaL_checkstring(L, 1);
    const std::string name = rawName ? rawName : "";
    if (name.empty()) luaL_error(L, "module name is empty");

    std::vector<std::string> candidates;
    candidates.push_back(name);
    const std::filesystem::path requested(name);
    if (!requested.has_extension()) {
        candidates.push_back(name + ".lua");
        candidates.push_back(name + ".mod");
    }

    std::optional<std::filesystem::path> path;
    std::string code;
    for (const std::string& candidate : candidates) {
        auto resolved = ResolveRuntimePath(rt, candidate);
        if (resolved && ReadTextFile(*resolved, code)) {
            path = std::move(resolved);
            break;
        }
    }
    if (!path) luaL_error(L, "module '%s' not found", name.c_str());

    Luau::CompileOptions opts;
    std::string bytecode;
    try {
        bytecode = Luau::compile(rt->fullspeed_luau ? code : InstrumentCommodieselCycles(code,rt->timing_for_compile()), opts);
    } catch (const Luau::CompileError& error) {
        luaL_error(L, "%s", error.what());
    }
    if (luau_load(L, path->filename().string().c_str(), bytecode.c_str(), bytecode.size(), 0) != 0) {
        lua_error(L);
        return 0;
    }

    // Return the loaded function; the Lua require wrapper runs it outside a
    // non-yieldable C call, so instrumented modules may suspend normally.
    return 1;
}

// Vector2 userdata -------------------------------------------------
int lua_vector2_new_ud(lua_State* L) {
    double x = lua_tonumber(L, 1);
    double y = lua_tonumber(L, 2);
    auto* v = static_cast<Vec2*>(lua_newuserdata(L, sizeof(Vec2)));
    v->x = static_cast<float>(x);
    v->y = static_cast<float>(y);
    luaL_getmetatable(L, "Vector2MT");
    lua_setmetatable(L, -2);
    return 1;
}

static Vec2* CheckVec2(lua_State* L, int idx) {
    return static_cast<Vec2*>(luaL_checkudata(L, idx, "Vector2MT"));
}

int lua_vector2_index(lua_State* L) {
    auto* v = CheckVec2(L, 1);
    const char* key = luaL_checkstring(L, 2);
    if (strcmp(key, "X") == 0 || strcmp(key, "x") == 0) {
        lua_pushnumber(L, v->x);
        return 1;
    }
    if (strcmp(key, "Y") == 0 || strcmp(key, "y") == 0) {
        lua_pushnumber(L, v->y);
        return 1;
    }
    if (strcmp(key, "Magnitude") == 0) {
        lua_pushnumber(L, std::sqrt(v->x * v->x + v->y * v->y));
        return 1;
    }
    if (strcmp(key, "Unit") == 0) {
        float mag = std::sqrt(v->x * v->x + v->y * v->y);
        auto* u = static_cast<Vec2*>(lua_newuserdata(L, sizeof(Vec2)));
        if (mag == 0) {
            u->x = u->y = 0;
        } else {
            u->x = v->x / mag;
            u->y = v->y / mag;
        }
        luaL_getmetatable(L, "Vector2MT");
        lua_setmetatable(L, -2);
        return 1;
    }
    PushFormatted(L,"%s is not a valid member of Vector2",key); lua_error(L); return 0;
}

int lua_vector2_newindex(lua_State* L) {
    CheckVec2(L,1);
    const char* key=luaL_checkstring(L,2);
    if(strcmp(key,"X")==0 || strcmp(key,"x")==0 || strcmp(key,"Y")==0 || strcmp(key,"y")==0)
        PushFormatted(L,"%s member of Vector2 is read-only and cannot be assigned to",key);
    else PushFormatted(L,"%s is not a valid member of Vector2",key);
    lua_error(L); return 0;
}

int lua_vector2_add(lua_State* L) {
    auto* a = CheckVec2(L, 1);
    auto* b = CheckVec2(L, 2);
    auto* r = static_cast<Vec2*>(lua_newuserdata(L, sizeof(Vec2)));
    r->x = a->x + b->x;
    r->y = a->y + b->y;
    luaL_getmetatable(L, "Vector2MT");
    lua_setmetatable(L, -2);
    return 1;
}

int lua_vector2_sub(lua_State* L) {
    auto* a = CheckVec2(L, 1);
    auto* b = CheckVec2(L, 2);
    auto* r = static_cast<Vec2*>(lua_newuserdata(L, sizeof(Vec2)));
    r->x = a->x - b->x;
    r->y = a->y - b->y;
    luaL_getmetatable(L, "Vector2MT");
    lua_setmetatable(L, -2);
    return 1;
}

int lua_vector2_mul(lua_State* L) {
    auto* a = CheckVec2(L, 1);
    double s = luaL_checknumber(L, 2);
    auto* r = static_cast<Vec2*>(lua_newuserdata(L, sizeof(Vec2)));
    r->x = a->x * static_cast<float>(s);
    r->y = a->y * static_cast<float>(s);
    luaL_getmetatable(L, "Vector2MT");
    lua_setmetatable(L, -2);
    return 1;
}

int lua_vector2_div(lua_State* L) {
    auto* a = CheckVec2(L, 1);
    double s = luaL_checknumber(L, 2);
    auto* r = static_cast<Vec2*>(lua_newuserdata(L, sizeof(Vec2)));
    r->x = a->x / static_cast<float>(s);
    r->y = a->y / static_cast<float>(s);
    luaL_getmetatable(L, "Vector2MT");
    lua_setmetatable(L, -2);
    return 1;
}

int lua_vector2_unm(lua_State* L) {
    auto* a = CheckVec2(L, 1);
    auto* r = static_cast<Vec2*>(lua_newuserdata(L, sizeof(Vec2)));
    r->x = -a->x;
    r->y = -a->y;
    luaL_getmetatable(L, "Vector2MT");
    lua_setmetatable(L, -2);
    return 1;
}

int lua_vector2_tostring(lua_State* L) {
    auto* a = CheckVec2(L, 1);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.9g, %.9g", a->x, a->y);
    lua_pushstring(L, buf);
    return 1;
}

Texture* CheckTexture(lua_State* L, int idx) {
    TextureHandle* handle = nullptr;
    if (lua_istable(L, idx)) {
        if (lua_getmetatable(L, idx)) {
            lua_getfield(L, -1, "__texture_handle");
            if (lua_type(L, -1) == LUA_TUSERDATA) handle = static_cast<TextureHandle*>(luaL_checkudata(L, -1, "TextureMT"));
            lua_pop(L, 2);
        }
    } else if (lua_type(L, idx) == LUA_TUSERDATA) handle = static_cast<TextureHandle*>(luaL_checkudata(L, idx, "TextureMT"));
    if (!handle) { luaL_error(L, "texture expected"); return nullptr; }
    if (!handle->ptr || handle->id <= 0 || handle->ptr->id != handle->id) {
        luaL_error(L, "texture no longer exists");
    }
    return handle->ptr;
}

Sprite* CheckSprite(lua_State* L, int idx) {
    auto* ud = static_cast<SpriteHandle*>(luaL_checkudata(L, idx, "SpriteMT"));
    if (!ud->ptr || ud->id <= 0 || ud->ptr->id != ud->id) {
        luaL_error(L, "sprite no longer exists");
    }
    return ud->ptr;
}


void PushSpriteCustomTable(lua_State* L, int id, bool create) {
    lua_getfield(L, LUA_REGISTRYINDEX, "__sprite_custom_fields");
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        if (!create) {
            lua_pushnil(L);
            return;
        }
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, "__sprite_custom_fields");
    }
    const int rootIndex = lua_gettop(L);
    lua_rawgeti(L, rootIndex, id);
    if (lua_isnil(L, -1) && create) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_rawseti(L, rootIndex, id);
    }
    lua_remove(L, rootIndex);  // leave only the per-sprite table/nil
}

void ClearSpriteCustomTable(lua_State* L, int id) {
    lua_getfield(L, LUA_REGISTRYINDEX, "__sprite_custom_fields");
    if (lua_istable(L, -1)) {
        lua_pushnil(L);
        lua_rawseti(L, -2, id);
    }
    lua_pop(L, 1);
}

int lua_stop(lua_State* L) {
    auto* rt = GetRuntime(L);
    // Default: stop the current script without closing the shell window.
    // If caller passes true, also close the emulator.
    bool quit_all = lua_toboolean(L, 1);
    if (quit_all) {
        rt->running = false;
    }
    RequestScriptStop(rt, {});
    if (CurrentCpu(rt, L) && lua_isyieldable(L)) return lua_yield(L, 0);
    return 0;
}

double NoteToFrequency(const std::string& note) {
    if (note.empty()) return 0.0;
    const unsigned char first = static_cast<unsigned char>(note.front());
    if (std::isdigit(first) || note.front() == '+' || note.front() == '-' || note.front() == '.') {
        char* end = nullptr;
        const double frequency = std::strtod(note.c_str(), &end);
        return end != note.c_str() && *end == '\0' ? frequency * kPitchScale : 0.0;
    }
    static const std::unordered_map<std::string, int> semis = {
        {"c", 0},  {"c#", 1}, {"d", 2},  {"d#", 3}, {"e", 4},  {"f", 5},
        {"f#", 6}, {"g", 7},  {"g#", 8}, {"a", 9},  {"a#", 10}, {"b", 11}};
    std::string n = note;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char character) {
        return static_cast<char>(std::tolower(character));
    });
    const std::size_t octaveOffset = n.size() >= 2 && n[1] == '#' ? 2 : 1;
    if (octaveOffset >= n.size()) return 0.0;
    const std::string key = n.substr(0, octaveOffset);
    int octave = 0;
    const char* octaveBegin = n.data() + octaveOffset;
    const char* octaveEnd = n.data() + n.size();
    const auto [parsedEnd, error] = std::from_chars(octaveBegin, octaveEnd, octave);
    if (error != std::errc{} || parsedEnd != octaveEnd) return 0.0;
    auto it = semis.find(key);
    if (it == semis.end()) return 0.0;
    int semitone = it->second + (octave - 4) * 12;
    return 440.0 * std::pow(2.0, (semitone - 9) / 12.0) * kPitchScale;
}

double DutyFromInt(int duty) {
    switch (duty) {
        case 0:
        case 1:
            return 0.125;
        case 2:
            return 0.25;
        case 3:
            return 0.5;
        case 4:
            return 0.75;
        default:
            return 0.5;
    }
}

double ClampChannelVolume(double volume) {
    // Commodiesel scripts use values above 1.0 for accents.
    return std::clamp(volume, 0.0, 2.0);
}

double OnePoleLowpass(double in, double& state, double cutoff, double sample_rate) {
    cutoff = std::clamp(cutoff, 20.0, sample_rate * 0.45);
    constexpr double kPi = 3.14159265358979323846;
    double rc = 1.0 / (2.0 * kPi * cutoff);
    double dt = 1.0 / sample_rate;
    double a = dt / (rc + dt);
    state += a * (in - state);
    return state;
}

double PolyBlep(double t, double dt) {
    if (dt <= 0.0) return 0.0;
    if (t < dt) {
        t /= dt;
        return t + t - t * t - 1.0;
    }
    if (t > 1.0 - dt) {
        t = (t - 1.0) / dt;
        return t * t + t + t + 1.0;
    }
    return 0.0;
}

int lua_beep(lua_State* L) {
    auto* rt = GetRuntime(L);
    double freq = luaL_checknumber(L, 1);
    double duration = luaL_optnumber(L, 2, 0.1);  // shorter default blip
    LockRuntimeAudio(*rt);
    rt->audio.pulse1.freq = freq;
    rt->audio.pulse1.volume = 1.0;
    rt->audio.pulse1.duty = 0.5;
    rt->audio.pulse1.ttl_samples = (duration > 0.0) ? static_cast<int>(duration * rt->sample_rate) : -1;
    rt->audio.pulse1.active = true;
    UnlockRuntimeAudio(*rt);
    return 0;
}

// Process host events without calling Lua from inside a running Lua callback.
// Keyboard input is preserved for the regular event dispatcher; stop and close
// are host controls and may be handled immediately at VM safepoints.
void PumpHostOnly(Runtime& rt) {
    if (!(SDL_WasInit(SDL_INIT_EVENTS) & SDL_INIT_EVENTS)) return;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (HandleTerminalEvent(rt,event)) { if(rt.stop_script_requested || !rt.running) break; continue; }
        if (event.type == SDL_EVENT_QUIT) {
            rt.running = false;
            RequestScriptStop(&rt, "stopped");
            break;
        }
        if(event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED && rt.window && event.window.windowID==SDL_GetWindowID(rt.window)) {
            RequestScriptStop(&rt,"stopped"); break;
        }
        if (event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP) continue;
        if(!rt.window || event.key.windowID!=SDL_GetWindowID(rt.window)) continue;
        if(event.key.key==SDLK_ESCAPE){
            if(event.type==SDL_EVENT_KEY_DOWN&&!event.key.repeat){RequestScriptStop(&rt,"stopped");break;}
            continue;
        }
        if (event.type == SDL_EVENT_KEY_DOWN &&
            (event.key.key == SDLK_F10 ||
             (event.key.key == 'c' && (event.key.mod & SDL_KMOD_CTRL)))) {
            RequestScriptStop(&rt, "stopped");
            break;
        }
        rt.deferred_keyboard_events.push_back(event);
    }
}

// Luau 0.747 invokes this hook at VM safepoints, even with uninstrumented
// source. Do not interrupt GC or yield across a native C/metamethod boundary.
// Only the SDL/main thread accesses the VM and runtime graphics state.
void HostInterrupt(lua_State* L, int gc) {
    if (gc >= 0) return;
    auto* rt = GetRuntime(L);
    if (!rt) return;
    auto* cpu = CurrentCpu(rt, L);
    if (rt->stop_script_requested) {
        if (cpu && lua_isyieldable(L)) { lua_yield(L, 0); return; }
        luaL_error(L, "script stopped");
        return;
    }
    if (cpu && (cpu->pending_yield||cpu->pace_pending()) && lua_isyieldable(L)) {
        const bool paced=cpu->pace_pending()&&cpu->settle_pace(SDL_GetTicksNS());
        if (cpu->pending_yield&&cpu->exhausted(rt->effective_turbo())) {
            cpu->consume_budget(rt->effective_turbo());
            lua_yield(L, 0);
            return;
        }
        cpu->pending_yield = false;
        if(paced){cpu->host_yield();lua_yield(L,0);return;}
    }
    if ((++rt->interrupt_samples & kInterruptSampleMask) != 0) return;
    const auto now = SDL_GetTicksNS();
    const bool yieldable = lua_isyieldable(L) != 0;
    // Native callbacks may run longer than a host quantum. Do not turn a
    // wall-clock delay into a guest error; defer suspension to a yieldable
    // safepoint. Host event pumping below still permits explicit cancellation.
    if (cpu && cpu->time_exhausted(now) && yieldable) {
        cpu->host_yield();
        lua_yield(L, 0);
        return;
    }
    // Keep host events serviced while a non-yieldable callback is active.
    // Never suspend through a C frame or run another guest callback here.
    if ((!cpu || !yieldable) && now - rt->last_host_event_pump_ns >= kHostEventIntervalNs) {
        rt->last_host_event_pump_ns = now;
        PumpHostOnly(*rt);
        // Selection and resize updates remain visible inside long callbacks.
        if(rt->terminalDisplay.window)DrawTerminal(*rt);
        if (rt->stop_script_requested) luaL_error(L, "script stopped");
    }
}

// Timing checkpoints use a static profile of the upcoming straight-line
// operations. A loop checkpoint still charges exactly one logical entry.
int CpuCheckpoint(lua_State* L,bool logical) {
    auto* rt=GetRuntime(L);
    auto* cpu=CurrentCpu(rt,L);
    if(!cpu||rt->fullspeed_luau)return 0;
    const bool yieldable=lua_isyieldable(L)!=0;
    const bool exhausted=logical&&cpu->charge(rt->effective_turbo(),!yieldable);
    if(rt->stop_script_requested){
        if(yieldable)return lua_yield(L,0);
        luaL_error(L,"script stopped");return 0;
    }
    bool paced=false;
    if(rt->calibrated_timing){
        const int id=lua_tointeger(L,1);
        const bool pending=cpu->add_work(rt->timing_profiles.work(id));
        if(pending&&yieldable)paced=cpu->settle_pace(SDL_GetTicksNS());
    }
    if(exhausted){
        if(!yieldable){cpu->pending_yield=true;return 0;}
        cpu->consume_budget(rt->effective_turbo());
        return lua_yield(L,0);
    }
    if(paced){cpu->host_yield();return lua_yield(L,0);}
    if(logical)cpu->pending_yield=false;
    return 0;
}
int lua_cd_cycle(lua_State* L){return CpuCheckpoint(L,true);}
int lua_cd_pace(lua_State* L){return CpuCheckpoint(L,false);}

int lua_os_getenv(lua_State* L) {
    auto* rt = GetRuntime(L);
    if (lua_type(L,1) != LUA_TSTRING) return RawError(L,"os.getenv expects a variable name");
    const char* name = lua_tostring(L,1);
    auto found = rt->shell_env.find(name);
    if (found == rt->shell_env.end()) lua_pushnil(L);
    else lua_pushstring(L, found->second.c_str());
    return 1;
}

int lua_os_setenv(lua_State* L) {
    auto* rt = GetRuntime(L);
    const char* name = luaL_checkstring(L, 1);
    const char* value = luaL_checkstring(L, 2);
    rt->shell_env[name] = value;
    return 0;
}

int lua_os_env(lua_State* L) {
    auto* rt = GetRuntime(L);
    lua_newtable(L);
    for (const auto& item : rt->shell_env) {
        lua_pushlstring(L, item.second.data(), item.second.size());
        lua_setfield(L, -2, item.first.c_str());
    }
    return 1;
}

int lua_os_turbo(lua_State* L) {
    auto* rt = GetRuntime(L);
    const int speed = luaL_checkinteger(L, 1);
    if (speed < kTurboMin || speed > kTurboMax) luaL_error(L, "turbo must be 1..600 (verified range)");
    rt->select_turbo(speed); // preserve each thread's gross charge and wait credit
    return 0;
}

int lua_wait(lua_State* L) {
    auto* rt = GetRuntime(L);
    if (!lua_isnoneornil(L,1) && !lua_isnumber(L,1)) {
        PushFormatted(L,"ServerScriptService.Modules.Program:1505: invalid argument #1 to 'wait' (number expected, got %s)",lua_typename(L,lua_type(L,1))); lua_error(L); return 0;
    }
    const double seconds = luaL_optnumber(L, 1, 0.0);
    if (!std::isfinite(seconds) || seconds > kMaxWaitSeconds)
        luaL_error(L, "wait duration must be finite and no greater than 24 hours");
    auto* cpu = CurrentCpu(rt, L);
    if (!cpu || !lua_isyieldable(L)) luaL_error(L, "wait requires a yieldable scheduled thread");
    if (!rt->fullspeed_luau) cpu->grant_wait_credit(rt->effective_turbo());
    const auto now = SDL_GetTicksNS();
    const auto duration = static_cast<Uint64>(std::ceil(std::max(0.0, seconds) * 1e9));
    cpu->suspend_until(now, duration, true);
    return lua_yield(L, 0);
}

// color3.fromPalette
void PushPaletteColor3(lua_State* L, std::uint8_t idx) {
    const std::uint32_t argb = PaletteIndexToARGB(idx);
    const lua_Number r = static_cast<float>((argb >> 16) & 0xFFu) / 255.0f;
    const lua_Number g = static_cast<float>((argb >> 8) & 0xFFu) / 255.0f;
    const lua_Number b = static_cast<float>(argb & 0xFFu) / 255.0f;
    lua_createtable(L, 0, 6);
    lua_pushnumber(L, r); lua_setfield(L, -2, "r");
    lua_pushnumber(L, g); lua_setfield(L, -2, "g");
    lua_pushnumber(L, b); lua_setfield(L, -2, "b");
    lua_pushnumber(L, r); lua_setfield(L, -2, "R");
    lua_pushnumber(L, g); lua_setfield(L, -2, "G");
    lua_pushnumber(L, b); lua_setfield(L, -2, "B");
}

int lua_color3_new(lua_State* L) {
    double r = lua_tonumber(L, 1);
    double g = lua_tonumber(L, 2);
    double b = lua_tonumber(L, 3);
    lua_createtable(L, 0, 6);
    lua_pushnumber(L, static_cast<lua_Number>(static_cast<float>(r)));
    lua_setfield(L, -2, "r");
    lua_pushnumber(L, static_cast<lua_Number>(static_cast<float>(g)));
    lua_setfield(L, -2, "g");
    lua_pushnumber(L, static_cast<lua_Number>(static_cast<float>(b)));
    lua_setfield(L, -2, "b");
    lua_pushnumber(L, static_cast<lua_Number>(static_cast<float>(r)));
    lua_setfield(L, -2, "R");
    lua_pushnumber(L, static_cast<lua_Number>(static_cast<float>(g)));
    lua_setfield(L, -2, "G");
    lua_pushnumber(L, static_cast<lua_Number>(static_cast<float>(b)));
    lua_setfield(L, -2, "B");
    return 1;
}

int lua_color3_from_palette(lua_State* L) {
    int idx = 0;
    if (!PaletteValue(L, 1, idx)) return 0;
    PushPaletteColor3(L, static_cast<std::uint8_t>(idx));
    return 1;
}

int lua_vector3_new(lua_State* L) {
    double x = lua_tonumber(L, 1);
    double y = lua_tonumber(L, 2);
    double z = lua_tonumber(L, 3);
    lua_createtable(L, 0, 6);
    lua_pushnumber(L, static_cast<lua_Number>(x));
    lua_setfield(L, -2, "x");
    lua_pushnumber(L, static_cast<lua_Number>(y));
    lua_setfield(L, -2, "y");
    lua_pushnumber(L, static_cast<lua_Number>(z));
    lua_setfield(L, -2, "z");
    lua_pushnumber(L, static_cast<lua_Number>(x));
    lua_setfield(L, -2, "X");
    lua_pushnumber(L, static_cast<lua_Number>(y));
    lua_setfield(L, -2, "Y");
    lua_pushnumber(L, static_cast<lua_Number>(z));
    lua_setfield(L, -2, "Z");
    return 1;
}

// texture.new(size: vector2, pixeldata: table)
int lua_texture_new(lua_State* L) {
    auto* rt = GetRuntime(L);
    if (!IsVector2(L, 1)) return RawError(L, "texture size must be a vector2");
    Vec2 size = TableToVec2(L, 1);
    if (!IsFiniteVec2(size)) return RawError(L, "texture size must be finite");
    int w = static_cast<int>(std::clamp(size.x, 1.0f, 8.0f));
    int h = static_cast<int>(std::clamp(size.y, 1.0f, 128.0f));
    std::size_t needed = static_cast<std::size_t>(w * h);
    if (!lua_isnoneornil(L, 3)) luaL_error(L, "texture.new does not accept a custom alpha channel");
    const std::size_t neededBytes = needed;
    if (!lua_isnoneornil(L, 2) && !lua_istable(L, 2)) return RawError(L, "pixel data must be a table of colours");
    std::size_t len = lua_istable(L,2) ? lua_objlen(L,2) : 0;
    if (len > needed) {
        std::size_t prefix = 0;
        for (; prefix < len && prefix <= needed; ++prefix) {
            lua_rawgeti(L,2,static_cast<int>(prefix+1)); bool missing=lua_isnil(L,-1); lua_pop(L,1);
            if (missing) break;
        }
        if (prefix > needed) {
            PushFormatted(L, "texture data too large: data exceeds buffer by %d pixels.", static_cast<int>(len-needed));
            lua_error(L); return 0;
        }
        len = prefix;
    }
    std::size_t capacity = VramCapacityBytes(rt);
    if (!rt->unlimited_vram &&
        (rt->render.vram_used > capacity || neededBytes > capacity - rt->render.vram_used)) {
        luaL_error(L, "vram exceeded (%dKB)", static_cast<int>(capacity / 1024));
    }

    Texture* stored = nullptr;
    for (auto& candidate : rt->textures) {
        if (candidate && candidate->id == 0) {
            stored = candidate.get();
            break;
        }
    }
    if (!stored) {
        if (rt->textures.size() >= kMaxStoredTextures) {
            luaL_error(L, "texture storage exhausted");
        }
        try {
            rt->textures.push_back(std::make_unique<Texture>());
        } catch (const std::bad_alloc&) {
            luaL_error(L, "unable to allocate texture storage");
        }
        stored = rt->textures.back().get();
    }
    if (rt->next_texture_id <= 0 || rt->next_texture_id == (std::numeric_limits<int>::max)()) {
        luaL_error(L, "texture id space exhausted");
    }

    if (stored->gpu) { SDL_DestroyTexture(stored->gpu); stored->gpu = nullptr; }
    stored->dirty = true;
    stored->uploaded_once = false;
    stored->last_set_frame = static_cast<std::uint64_t>(-1);
    try {
        stored->pixels.assign(needed, 0);
        stored->dirty_rows.assign(static_cast<std::size_t>(h), 1);
        stored->alpha.clear();
    } catch (const std::bad_alloc&) {
        stored->pixels.clear();
        stored->alpha.clear();
        luaL_error(L, "unable to allocate texture pixels");
    }
    stored->w = w;
    stored->h = h;
    for (std::size_t i = 0; i < len; ++i) {
        lua_rawgeti(L, 2, static_cast<int>(i + 1));
        if (lua_isnil(L,-1)) { lua_pop(L,1); break; }
        int v = 0; PaletteValue(L, -1, v); lua_pop(L, 1);
        stored->pixels[i] = static_cast<std::uint8_t>(v);
    }
    stored->id = rt->next_texture_id++;
    rt->render.vram_used += neededBytes;
    lua_newtable(L);
    PushVec2(L, Vec2{static_cast<float>(w), static_cast<float>(h)});
    lua_setfield(L, -2, "size");
    lua_newtable(L);
    auto* handle = static_cast<TextureHandle*>(lua_newuserdata(L, sizeof(TextureHandle)));
    handle->ptr = stored;
    handle->id = stored->id;
    luaL_getmetatable(L, "TextureMT");
    lua_setmetatable(L, -2);
    lua_setfield(L, -2, "__texture_handle");
    luaL_getmetatable(L, "TextureMT");
    lua_setfield(L, -2, "__index");
    lua_pushstring(L, "Texture"); lua_setfield(L, -2, "__metatable");
    lua_setmetatable(L, -2);
    return 1;
}

int lua_texture_setpixels(lua_State* L) {
    auto* tex = CheckTexture(L, 1);
    if (!lua_istable(L, 2)) return RawError(L, "pixel data must be a table of colours");
    std::size_t offset = 0;
    if (!lua_isnoneornil(L, 3)) {
        const double n = lua_tonumber(L, 3);
        if (lua_type(L, 3) != LUA_TNUMBER || !std::isfinite(n) || n < 0 || n != std::floor(n) || n > static_cast<double>(tex->pixels.size()))
            return RawError(L, "texture offset must be a whole number of pixels from 0");
        offset = static_cast<std::size_t>(n);
    }
    std::size_t len = lua_objlen(L,2);
    const std::size_t remaining = tex->pixels.size() - offset;
    if (len > remaining) {
        std::size_t prefix = 0;
        for (; prefix < len && prefix <= remaining; ++prefix) {
            lua_rawgeti(L,2,static_cast<int>(prefix+1)); bool missing=lua_isnil(L,-1); lua_pop(L,1);
            if (missing) break;
        }
        if (prefix > remaining) {
            PushFormatted(L, "texture data too large: data exceeds buffer by %d pixels.", static_cast<int>(len-remaining));
            lua_error(L); return 0;
        }
        len = prefix;
    }
    for (std::size_t i = 0; i < len; ++i) {
        lua_rawgeti(L, 2, static_cast<int>(i + 1));
        if (lua_isnil(L,-1)) { lua_pop(L,1); len=i; break; }
        int v = 0; PaletteValue(L, -1, v); lua_pop(L, 1);
        tex->pixels[offset + i] = static_cast<std::uint8_t>(v);
    }
    if (len != 0) {
        const std::size_t first = offset / static_cast<std::size_t>(tex->w);
        const std::size_t last = (offset + len - 1) / static_cast<std::size_t>(tex->w);
        for (std::size_t row = first; row <= last; ++row) tex->dirty_rows[row] = 1;
        tex->dirty = true;
    }
    auto* rt = GetRuntime(L);
    const bool duplicate = tex->last_set_frame == rt->frame_index;
    tex->last_set_frame = rt->frame_index;
    if (duplicate) {
        // Device pacing is independent of Lua CPU accounting.
        auto* cpu = CurrentCpu(rt, L);
        if (cpu && lua_isyieldable(L)) {
            cpu->suspend_until(SDL_GetTicksNS(), 0, false);
            return lua_yield(L, 0);
        }
    }
    return 0;
}

int lua_texture_setpixel(lua_State* L) {
    auto* tex = CheckTexture(L, 1);
    if (lua_type(L, 2) != LUA_TNUMBER || lua_type(L, 3) != LUA_TNUMBER)
        return RawError(L, "SetPixel expects x, y and a colour");
    const double dx = lua_tonumber(L, 2), dy = lua_tonumber(L, 3);
    int value = 0;
    if (!PaletteValue(L, 4, value) || !std::isfinite(dx) || !std::isfinite(dy) || dx < 0 || dy < 0 || dx >= tex->w || dy >= tex->h) {
        lua_pushboolean(L, 0); return 1;
    }
    const int x = static_cast<int>(dx), y = static_cast<int>(dy);
    tex->pixels[static_cast<std::size_t>(y * tex->w + x)] = static_cast<std::uint8_t>(value);
    tex->dirty_rows[static_cast<std::size_t>(y)] = 1;
    tex->dirty = true;
    lua_pushboolean(L, 1);
    return 1;
}

int lua_texture_getpixel(lua_State* L) {
    auto* tex = CheckTexture(L, 1);
    if (lua_type(L, 2) != LUA_TNUMBER || lua_type(L, 3) != LUA_TNUMBER) return RawError(L, "GetPixel expects x and y");
    const double dx = lua_tonumber(L, 2), dy = lua_tonumber(L, 3);
    if (!std::isfinite(dx) || !std::isfinite(dy) || dx < 0 || dy < 0 || dx >= tex->w || dy >= tex->h) { lua_pushnil(L); return 1; }
    const int x = static_cast<int>(dx), y = static_cast<int>(dy);
    lua_pushinteger(L, tex->pixels[static_cast<std::size_t>(y * tex->w + x)]);
    return 1;
}

int lua_texture_fill(lua_State* L) {
    auto* tex = CheckTexture(L, 1);
    int value = 0;
    if (!PaletteValue(L, 2, value)) return RawError(L, "fill colour must be a palette colour from 0 to 255");
    std::fill(tex->pixels.begin(), tex->pixels.end(), static_cast<std::uint8_t>(value));
    std::fill(tex->dirty_rows.begin(), tex->dirty_rows.end(), 1);
    tex->dirty = true;
    return 0;
}

int lua_texture_destroy(lua_State* L) {
    auto* tex = CheckTexture(L, 1);
    auto* rt = GetRuntime(L);
    rt->render.vram_used -= tex->pixels.size();
    for (auto& sprite : rt->sprites) {
        if (sprite && sprite->tex == tex) {
            ClearSpriteCustomTable(L,sprite->id);
            sprite->tex = nullptr;
            sprite->visible = false;
            sprite->id = 0;
        }
    }
    if (tex->gpu) {
        SDL_DestroyTexture(tex->gpu);
        tex->gpu = nullptr;
    }
    tex->pixels.clear();
    tex->alpha.clear();
    tex->dirty_rows.clear();
    tex->uploaded_once = false;
    tex->dirty = true;
    tex->id = 0;
    return 0;
}

static Sprite* AcquireSpriteSlot(Runtime* rt,lua_State* L) {
    constexpr std::size_t kActiveSpriteLimit = 100;

    std::size_t oldestActiveIdx = std::numeric_limits<std::size_t>::max();
    int oldestId = std::numeric_limits<int>::max();
    std::size_t activeCount = 0;
    Sprite* reusable = nullptr;

    for (std::size_t i = 0; i < rt->sprites.size(); ++i) {
        Sprite* s = rt->sprites[i].get();
        if (s && s->id == 0 && !reusable) reusable = s;
        bool active = s && s->tex != nullptr && s->visible;
        if (active) {
            ++activeCount;
            if (s->id < oldestId) {
                oldestId = s->id;
                oldestActiveIdx = i;
            }
        }
    }

    if (activeCount >= kActiveSpriteLimit && oldestActiveIdx != std::numeric_limits<std::size_t>::max()) {
        // Stock Commodiesel removes the oldest sprite when the 100-sprite
        // ceiling is crossed. Invalidate that handle and recycle its slot.
        Sprite* oldest = rt->sprites[oldestActiveIdx].get();
        ClearSpriteCustomTable(L,oldest->id);
        oldest->tex = nullptr;
        oldest->visible = false;
        oldest->id = 0;
        if (!reusable) reusable = oldest;
    }

    if (reusable) return reusable;
    if (rt->sprites.size() >= kMaxStoredSprites) return nullptr;
    try {
        rt->sprites.push_back(std::make_unique<Sprite>());
    } catch (const std::bad_alloc&) {
        return nullptr;
    }
    return rt->sprites.back().get();
}

int lua_sprite_new(lua_State* L) {
    auto* rt = GetRuntime(L);
    auto* tex = CheckTexture(L, 1);
    Vec2 size{static_cast<float>(tex->w), static_cast<float>(tex->h)};
    if (!lua_isnoneornil(L, 2)) {
        if (!lua_istable(L, 2) && !IsVector2(L, 2)) {
            luaL_error(L, "sprite size must be vector2");
        }
        size = TableToVec2(L, 2);
    }
    // Default position: center the sprite on the current framebuffer (matches original Commodiesel behavior).
    Vec2 pos{static_cast<float>(rt->fb_width) * 0.5f - size.x * 0.5f,
             static_cast<float>(rt->fb_height) * 0.5f - size.y * 0.5f};
    if (!lua_isnoneornil(L, 3)) {
        if (!lua_istable(L, 3) && !IsVector2(L, 3)) {
            luaL_error(L, "sprite position must be vector2");
        }
        pos = TableToVec2(L, 3);
    }
    if (!IsFiniteVec2(size) || size.x <= 0.0f || size.y <= 0.0f) {
        luaL_error(L, "sprite size must be finite and positive");
    }
    if (size.x > 8.0f || size.y > 128.0f) {
        luaL_error(L, "sprite too large (max 8x128)");
    }
    if (!IsBoundedVec2(pos, kMaxSpriteCoordinate)) {
        luaL_error(L, "sprite position must be finite and within supported bounds");
    }
    if (rt->next_sprite_id <= 0 || rt->next_sprite_id == (std::numeric_limits<int>::max)()) {
        luaL_error(L, "sprite id space exhausted");
    }
    Sprite* stored = AcquireSpriteSlot(rt,L);
    if (!stored) {
        luaL_error(L, "sprite storage exhausted");
    }
    stored->id = rt->next_sprite_id++;
    stored->tex = tex;
    stored->base_w = static_cast<int>(size.x);
    stored->base_h = static_cast<int>(size.y);
    stored->position = pos;
    stored->scale = {1, 1};
    stored->offset = {0, 0};
    stored->tilescale = {1, 1};
    stored->scaletype = 1;
    stored->zindex = 1;
    stored->opacity = 1.0f;
    stored->visible = true;
    rt->graphics_requested = true;
    auto* ud = static_cast<SpriteHandle*>(lua_newuserdata(L, sizeof(SpriteHandle)));
    ud->ptr = stored;
    ud->id = stored->id;
    luaL_getmetatable(L, "SpriteMT");
    lua_setmetatable(L, -2);
    return 1;
}

int lua_sprite_destroy(lua_State* L) {
    auto* sp = CheckSprite(L, 1);
    ClearSpriteCustomTable(L, sp->id);
    sp->visible = false;
    sp->tex = nullptr;
    sp->id = 0;
    return 0;
}

int lua_sprite_clone(lua_State* L) {
    auto* rt = GetRuntime(L);
    auto* sp = CheckSprite(L, 1);
    if (!sp->tex) {
        luaL_error(L, "sprite has no texture");
    }
    if (rt->next_sprite_id <= 0 || rt->next_sprite_id == (std::numeric_limits<int>::max)()) {
        luaL_error(L, "sprite id space exhausted");
    }
    const Sprite source = *sp;
    Sprite* stored = AcquireSpriteSlot(rt,L);
    if (!stored) {
        luaL_error(L, "sprite storage exhausted");
    }
    *stored = source;
    stored->id = rt->next_sprite_id++;
    stored->scale = {1,1};
    auto* ud = static_cast<SpriteHandle*>(lua_newuserdata(L, sizeof(SpriteHandle)));
    ud->ptr = stored;
    ud->id = stored->id;
    luaL_getmetatable(L, "SpriteMT");
    lua_setmetatable(L, -2);
    return 1;
}

int lua_sprite_index(lua_State* L) {
    auto* sp = CheckSprite(L, 1);
    const char* key = luaL_checkstring(L, 2);
    // check methods on metatable first
    lua_getmetatable(L, 1);
    lua_pushvalue(L, 2);
    lua_rawget(L, -2);
    if (!lua_isnil(L, -1)) {
        return 1;
    }
    lua_pop(L, 2);  // pop nil and metatable
    if (strcmp(key, "visible") == 0) {
        PushSpriteCustomTable(L, sp->id, false);
        if (lua_istable(L, -1)) { lua_getfield(L, -1, "visible"); if (!lua_isnil(L, -1)) return 1; lua_pop(L, 1); }
        lua_pushnil(L); return 1;
    }
    if (strcmp(key, "position") == 0) return PushVec2(L, sp->position);
    if (strcmp(key, "scale") == 0) return PushVec2(L, sp->scale);
    if (strcmp(key, "offset") == 0) return PushVec2(L, sp->offset);
    if (strcmp(key, "tilescale") == 0) return PushVec2(L, sp->tilescale);
    if (strcmp(key, "scaletype") == 0) {
        lua_pushinteger(L, sp->scaletype);
        return 1;
    }
    if (strcmp(key, "zindex") == 0) {
        lua_pushinteger(L, sp->zindex);
        return 1;
    }
    if (strcmp(key, "size") == 0) {
        Vec2 s{static_cast<float>(sp->base_w), static_cast<float>(sp->base_h)};
        return PushVec2(L, s);
    }
    if (strcmp(key, "absolutesize") == 0) {
        Vec2 s{static_cast<float>(sp->base_w * sp->scale.x), static_cast<float>(sp->base_h * sp->scale.y)};
        return PushVec2(L, s);
    }
    PushSpriteCustomTable(L, sp->id, false);
    if (lua_istable(L, -1)) {
        lua_pushvalue(L, 2);
        lua_rawget(L, -2);
        lua_remove(L, -2);
        return 1;
    }
    return 1;  // nil
}

int lua_sprite_newindex(lua_State* L) {
    auto* sp = CheckSprite(L, 1);
    const char* key = luaL_checkstring(L, 2);
    if (strcmp(key, "visible") == 0) {
        sp->visible=lua_toboolean(L,3);
        PushSpriteCustomTable(L, sp->id, true); lua_pushvalue(L, 3); lua_setfield(L, -2, "visible"); lua_pop(L,1); return 0;
    }
    if (strcmp(key, "size") == 0 || strcmp(key, "absolutesize") == 0) return 0;
    if (strcmp(key, "position") == 0) {
        Vec2 v;
        if (!IsVector2(L, 3)) { PushFormatted(L, "sprite position takes a vector2 (got %s)", lua_typename(L, lua_type(L,3))); lua_error(L); return 0; }
        v = TableToVec2(L,3);
        if (!IsBoundedVec2(v, kMaxSpriteCoordinate)) {
            luaL_error(L, "position must be finite and within supported bounds");
        }
        sp->position = v;
        return 0;
    }
    if (strcmp(key, "scale") == 0) {
        Vec2 v;
        if (!IsVector2(L, 3)) { PushFormatted(L, "sprite scale takes a vector2 (got %s)", lua_typename(L, lua_type(L,3))); lua_error(L); return 0; }
        v = TableToVec2(L,3);
        if (!IsBoundedVec2(v, kMaxSpriteScale)) {
            luaL_error(L, "scale must be finite and within supported bounds");
        }
        sp->scale = v;
        return 0;
    }
    if (strcmp(key, "offset") == 0) {
        Vec2 v;
        if (!IsVector2(L, 3)) { PushFormatted(L, "Unable to assign property ImageRectOffset. Vector2 expected, got %s", lua_typename(L, lua_type(L,3))); lua_error(L); return 0; }
        v = TableToVec2(L,3);
        if (!IsBoundedVec2(v, kMaxSpriteCoordinate)) {
            luaL_error(L, "offset must be finite and within supported bounds");
        }
        sp->offset = v;
        return 0;
    }
    if (strcmp(key, "tilescale") == 0) {
        Vec2 v;
        if (!ParseVec2Internal(L, 3, v)) {
            luaL_error(L, "tilescale must be vector2");
        }
        if (!IsBoundedVec2(v, kMaxSpriteScale) || v.x <= 0.0f || v.y <= 0.0f) {
            luaL_error(L, "tilescale must be finite and positive");
        }
        sp->tilescale = v;
        return 0;
    }
    if (strcmp(key, "scaletype") == 0) {
        if (lua_type(L,3) == LUA_TNUMBER) sp->scaletype = lua_tonumber(L,3) <= 1 ? 1 : 2;
        return 0;
    }
    if (strcmp(key, "zindex") == 0) {
        if (lua_type(L,3) != LUA_TNUMBER) {
            PushFormatted(L, "ServerScriptService.Components.Components.Plug and Play.Games.Terminal.Library.Sprite:210: invalid argument #1 to 'clamp' (number expected, got %s)", lua_typename(L,lua_type(L,3))); lua_error(L); return 0;
        }
        const double n = lua_tonumber(L,3);
        sp->zindex = std::isnan(n) ? 0 : static_cast<int>(std::clamp(n,-128.0,128.0));
        return 0;
    }
    if (lua_isfunction(L, 3)) return RawError(L, "sprite fields hold plain data: numbers, strings, vectors, plain tables. Make a new sprite to show another texture.");
    PushSpriteCustomTable(L, sp->id, true);
    lua_pushvalue(L, 2);
    lua_pushvalue(L, 3);
    lua_rawset(L, -3);
    lua_pop(L, 1);
    return 0;
}

// render.vram()
int lua_render_vram(lua_State* L) {
    auto* rt = GetRuntime(L);
    lua_pushinteger(L, static_cast<lua_Integer>(rt->render.vram_used));
    if (rt->unlimited_vram) lua_pushnumber(L, std::numeric_limits<double>::infinity());
    else lua_pushinteger(L, static_cast<lua_Integer>(VramCapacityBytes(rt)));
    return 2;
}

// Invalid Lua property values remain readable but never enter the host palette lookup.
void SaveRenderOverride(lua_State* L, const char* key, bool store) {
    lua_getfield(L,LUA_REGISTRYINDEX,"__render_overrides");
    if (!lua_istable(L,-1)) {
        lua_pop(L,1); lua_newtable(L); lua_pushvalue(L,-1); lua_setfield(L,LUA_REGISTRYINDEX,"__render_overrides");
    }
    if(store) lua_pushvalue(L,3); else lua_pushnil(L);
    lua_setfield(L,-2,key); lua_pop(L,1);
}
bool PushRenderOverride(lua_State* L, const char* key) {
    lua_getfield(L,LUA_REGISTRYINDEX,"__render_overrides");
    if(lua_istable(L,-1)) {
        lua_getfield(L,-1,key);
        if(!lua_isnil(L,-1)) {lua_remove(L,-2); return true;}
        lua_pop(L,1);
    }
    lua_pop(L,1); return false;
}

// render getter/setter
int lua_render_index(lua_State* L) {
    auto* rt = GetRuntime(L);
    const char* key = luaL_checkstring(L, 2);
    if (PushRenderOverride(L,key)) return 1;
    if (strcmp(key, "text") == 0) {
        lua_pushboolean(L, rt->render.text);
        return 1;
    }
    if (strcmp(key, "graphics") == 0) {
        lua_pushboolean(L, rt->render.graphics);
        return 1;
    }
    if (strcmp(key, "priority") == 0) {
        lua_pushnumber(L, rt->render.priority);
        return 1;
    }
    if (strcmp(key, "textbg") == 0) {
        lua_pushinteger(L, rt->render.textbg);
        return 1;
    }
    if (strcmp(key, "graphicsbg") == 0) {
        lua_pushinteger(L, rt->render.graphicsbg);
        return 1;
    }
    if (strcmp(key, "textcolour") == 0) {
        lua_pushinteger(L, rt->render.textcolour);
        return 1;
    }
    if (strcmp(key, "vram") == 0) {
        lua_pushcfunction(L, lua_render_vram, "render_vram");
        return 1;
    }
    lua_pushnil(L); return 1;
}

int lua_render_newindex(lua_State* L) {
    auto* rt = GetRuntime(L);
    const char* key = luaL_checkstring(L, 2);
    if (strcmp(key, "text") == 0) {
        SaveRenderOverride(L,key,lua_type(L,3)!=LUA_TBOOLEAN);
        rt->render.text = lua_toboolean(L, 3);
        return 0;
    }
    if (strcmp(key, "graphics") == 0) {
        SaveRenderOverride(L,key,lua_type(L,3)!=LUA_TBOOLEAN);
        rt->render.graphics = lua_toboolean(L, 3);
        if(rt->render.graphics) rt->graphics_requested=true;
        return 0;
    }
    if (strcmp(key, "priority") == 0) {
        if (lua_type(L,3) != LUA_TNUMBER) {
            PushFormatted(L, "ServerScriptService.Components.Components.Plug and Play.Games.Terminal.Library.Render:55: invalid argument #1 to 'clamp' (number expected, got %s)", lua_typename(L,lua_type(L,3))); lua_error(L); return 0;
        }
        rt->render.priority = std::clamp(lua_tonumber(L,3),-128.0,128.0);
        return 0;
    }
    if (strcmp(key, "textbg") == 0) {
        int value=0;
        const bool valid=PaletteValue(L,3,value);
        SaveRenderOverride(L,key,!valid);
        if(valid) rt->render.textbg = static_cast<std::uint8_t>(value);
        return 0;
    }
    if (strcmp(key, "graphicsbg") == 0) {
        int value=0;
        const bool valid=PaletteValue(L,3,value);
        SaveRenderOverride(L,key,!valid);
        if(valid) rt->render.graphicsbg = static_cast<std::uint8_t>(value);
        rt->graphics_requested=true;
        return 0;
    }
    if (strcmp(key, "textcolour") == 0) {
        int value=0;
        const bool valid=PaletteValue(L,3,value);
        SaveRenderOverride(L,key,!valid);
        if(valid) rt->render.textcolour = static_cast<std::uint8_t>(value);
        return 0;
    }
    luaL_error(L, "unknown render field");
    return 0;
}

// sound.Play(channel, note, volume, duty)
int lua_sound_play(lua_State* L) {
    auto* rt = GetRuntime(L);
    const double channel = lua_tonumber(L,1);
    if (lua_type(L,1)!=LUA_TNUMBER || !std::isfinite(channel) || channel<1 || channel>5 || channel!=std::floor(channel)) return 0;
    int ch = static_cast<int>(channel);
    // Channel 5 (sample) is currently unsupported in emulator audio. Keep it as a no-op
    // so scripts that probe/trigger sample playback do not crash.
    if (ch == 5) {
        return 0;
    }
    double freq = 0.0;
    if (!lua_isnoneornil(L, 2)) {
        if (lua_type(L,2)==LUA_TSTRING) {
            const char* note=lua_tostring(L,2); freq=NoteToFrequency(note);
            if(freq==0.0 && !lua_isnumber(L,2)) {
                PushFormatted(L,"unknown note '%s', notes are c0 to b8 (eg. \"c4\", \"a#3\") or a frequency in hz",note);
                lua_error(L); return 0;
            }
        }
        else freq = lua_tonumber(L, 2) * kPitchScale;
    }
    double volume = ClampChannelVolume(luaL_optnumber(L, 3, 1.0));
    int dutySel = luaL_optinteger(L, 4, 2);
    double duty = DutyFromInt(dutySel);
    AudioChannel* target = nullptr;
    if (ch == 1) target = &rt->audio.pulse1;
    else if (ch == 2) target = &rt->audio.pulse2;
    else if (ch == 3) target = &rt->audio.triangle;
    else if (ch == 4) target = &rt->audio.noise;
    double duration = luaL_optnumber(L, 5, -1.0);  // sustain until changed/stopped (matches Commodiesel scripts)
    LockRuntimeAudio(*rt);
    if (freq <= 0.0) {
        target->active = false;
        target->ttl_samples = -1;
        UnlockRuntimeAudio(*rt);
        return 0;
    }
    target->freq = freq;
    target->volume = volume;
    target->duty = duty;
    target->noise_short = (dutySel >= 3);
    target->ttl_samples = (duration > 0.0) ? static_cast<int>(duration * rt->sample_rate) : -1;
    target->active = true;
    UnlockRuntimeAudio(*rt);

    return 0;
}

// sound.Mod(channel, note?, volume?, duty?)
int lua_sound_mod(lua_State* L) {
    auto* rt = GetRuntime(L);
    const double channel = lua_tonumber(L,1);
    if (lua_type(L,1)!=LUA_TNUMBER || !std::isfinite(channel) || channel<1 || channel>5 || channel!=std::floor(channel)) return 0;
    int ch = static_cast<int>(channel);
    if (ch == 5) {
        return 0;
    }
    AudioChannel* target = nullptr;
    if (ch == 1) target = &rt->audio.pulse1;
    else if (ch == 2) target = &rt->audio.pulse2;
    else if (ch == 3) target = &rt->audio.triangle;
    else if (ch == 4) target = &rt->audio.noise;
    LockRuntimeAudio(*rt);
    if (!lua_isnoneornil(L, 2)) {
        if (lua_isstring(L, 2)) target->freq = NoteToFrequency(lua_tostring(L, 2));
        else target->freq = lua_tonumber(L, 2) * kPitchScale;
        target->active = target->freq > 0.0;
        target->ttl_samples = -1;
    }
    if (!lua_isnoneornil(L, 3)) target->volume = ClampChannelVolume(lua_tonumber(L, 3));
    if (!lua_isnoneornil(L, 4)) {
        int dutySel = lua_tointeger(L, 4);
        target->duty = DutyFromInt(dutySel);
        target->noise_short = (dutySel >= 3);
    }
    UnlockRuntimeAudio(*rt);
    return 0;
}

int lua_sound_setsample(lua_State* L) {
    (void)L;
    // Sample channel is intentionally unsupported; keep API no-op.
    return 0;
}

// os.makefile/readfile/clock/gettime/getclock/cls
int lua_os_makefile(lua_State* L) {
    auto* rt = GetRuntime(L);
    std::string name = luaL_checkstring(L, 1);
    size_t contentsLen = 0;
    const char* contents = luaL_checklstring(L, 2, &contentsLen);
    const auto path = ResolveRuntimePath(rt, name);
    if (!path || !FileMetadata::write(rt->fs_root,*path, std::string(contents, contentsLen))) {
        luaL_error(L, "unable to write file inside the virtual filesystem");
    }
    // Commodiesel scripts expect os.makefile to return the written file name.
    lua_pushstring(L, name.c_str());
    return 1;
}

int lua_os_readfile(lua_State* L) {
    auto* rt = GetRuntime(L);
    if (lua_type(L,1) != LUA_TSTRING) return RawError(L,"attempt to do file read operation with an invalid file name");
    std::string name = lua_tostring(L,1);
    const auto path = ResolveRuntimePath(rt, name);
    std::string contents;
    if (!path || !ReadTextFile(*path, contents)) {
        lua_pushboolean(L, 0);
        return 1;
    }
    lua_pushlstring(L, contents.data(), contents.size());
    return 1;
}


int lua_os_deletefile(lua_State* L) {
    auto* rt = GetRuntime(L);
    const std::string name = luaL_checkstring(L, 1);
    const auto path = ResolveRuntimePath(rt, name);
    std::error_code ec;
    const bool removed = path && std::filesystem::remove(*path, ec);
    if(removed&&!ec) FileMetadata::removed(rt->fs_root,*path);
    lua_pushboolean(L, removed && !ec);
    return 1;
}

int lua_os_isdir(lua_State* L) {
    auto* rt = GetRuntime(L);
    if (lua_type(L,1) != LUA_TSTRING) return RawError(L,"attempt to check a folder with an invalid path");
    const std::string name = lua_tostring(L,1);
    const auto path = ResolveRuntimePath(rt, name);
    std::error_code ec;
    lua_pushboolean(L, path && std::filesystem::is_directory(*path, ec) && !ec);
    return 1;
}

int lua_os_makedir(lua_State* L) {
    auto* rt = GetRuntime(L);
    const std::string name = luaL_checkstring(L, 1);
    const auto path = ResolveRuntimePath(rt, name);
    if (!path) {
        lua_pushboolean(L, 0);
        return 1;
    }
    std::error_code ec;
    const bool made = std::filesystem::create_directories(*path, ec);
    lua_pushboolean(L, !ec && (made || std::filesystem::is_directory(*path)));
    return 1;
}

int lua_os_listfiles(lua_State* L) {
    auto* rt = GetRuntime(L);
    if (!lua_isnoneornil(L,1) && lua_type(L,1) != LUA_TSTRING) return RawError(L,"attempt to list files with an invalid path");
    const std::string requested = lua_isnoneornil(L, 1) ? "." : lua_tostring(L, 1);
    const auto path = ResolveRuntimePath(rt, requested);
    std::error_code ec;
    if (!path || !std::filesystem::is_directory(*path,ec) || ec) {
        PushFormatted(L,"folder '%s' does not exist",requested.c_str()); lua_error(L); return 0;
    }
    std::vector<std::string> names;
    for (std::filesystem::directory_iterator it(*path, ec), end; !ec && it != end; it.increment(ec)) {
        std::string name = it->path().filename().string();
        std::error_code typeError;
        if (it->is_directory(typeError) && !typeError) name += "/";
        names.push_back(std::move(name));
    }
    std::sort(names.begin(), names.end());
    lua_createtable(L, static_cast<int>(names.size()), 0);
    for (std::size_t i = 0; i < names.size(); ++i) {
        lua_pushlstring(L, names[i].data(), names[i].size());
        lua_rawseti(L, -2, static_cast<int>(i + 1));
    }
    return 1;
}

int lua_os_getdir(lua_State* L) {
    auto* rt = GetRuntime(L);
    lua_pushlstring(L, rt->fs_dir.data(), rt->fs_dir.size());
    return 1;
}

int lua_os_setdir(lua_State* L) {
    auto* rt = GetRuntime(L);
    const std::string requested = luaL_checkstring(L, 1);
    const auto path = ResolveRuntimePath(rt, requested);
    std::error_code ec;
    if (!path || !std::filesystem::is_directory(*path, ec) || ec) {
        lua_pushboolean(L, 0);
        return 1;
    }
    const auto root = std::filesystem::weakly_canonical(rt->fs_root, ec);
    if (ec) { lua_pushboolean(L, 0); return 1; }
    const auto canonical = std::filesystem::weakly_canonical(*path, ec);
    if (ec) { lua_pushboolean(L, 0); return 1; }
    const auto rel = std::filesystem::relative(canonical, root, ec);
    if (ec) { lua_pushboolean(L, 0); return 1; }
    const std::string relString = rel.generic_string();
    rt->fs_dir = (relString.empty() || relString == ".") ? "/" : "/" + relString;
    lua_pushboolean(L, 1);
    return 1;
}

int lua_os_clock(lua_State* L) {
    lua_pushnumber(L, SDL_GetTicksNS() / 1e9);
    return 1;
}

int lua_os_gettime(lua_State* L) {
    std::time_t t = std::time(nullptr);
    std::tm lt{};
#ifdef _WIN32
    localtime_s(&lt, &t);
#else
    localtime_r(&t, &lt);
#endif
    lua_pushinteger(L, lt.tm_sec);
    lua_pushinteger(L, lt.tm_min);
    lua_pushinteger(L, lt.tm_hour);
    return 3;
}

int lua_os_getclock(lua_State* L) {
    std::time_t t = std::time(nullptr);
    std::tm lt{};
#ifdef _WIN32
    localtime_s(&lt, &t);
#else
    localtime_r(&t, &lt);
#endif
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", lt.tm_hour, lt.tm_min);
    lua_pushstring(L, buf);
    return 1;
}

int lua_os_cls(lua_State* L) {
    GetRuntime(L)->terminal.clear();
    return 0;
}

int lua_print(lua_State* L) {
    auto* rt=GetRuntime(L);
    const int n=lua_gettop(L);
    if(n==0) TerminalPrint(*rt,"");
    for(int i=1;i<=n;++i) {
        size_t len=0; const char* text=luaL_tolstring(L,i,&len);
        TerminalPrint(*rt,text?std::string_view(text,len):std::string_view());
        lua_pop(L,1);
    }
    return 0;
}

int lua_os_setline(lua_State* L) {
    auto* rt=GetRuntime(L);
    const double n=lua_tonumber(L,1);
    if(lua_type(L,1)!=LUA_TNUMBER || !std::isfinite(n) || n<1 || n>500 || n!=std::floor(n) || lua_type(L,2)!=LUA_TSTRING)
        return RawError(L,"attempt to set an invalid line, rows go from 1 to 500");
    const int row=static_cast<int>(n);
    size_t length=0;const char* text=lua_tolstring(L,2,&length);
    if(!rt->terminal.setLine(row,std::string_view(text,length))) return RawError(L,"setline text can not contain line breaks");
    return 0;
}

int lua_os_input(lua_State* L) {
    auto* rt=GetRuntime(L);auto* cpu=CurrentCpu(rt,L);
    if(!cpu||!lua_isyieldable(L)) luaL_error(L,"input requires a yieldable scheduled thread");
    if(rt->input_waiter) luaL_error(L,"another thread is waiting for input");
    if(rt->terminal.editing) luaL_error(L,"cannot request input while editing a file");
    size_t length=0;const char* prompt=luaL_optlstring(L,1,"",&length);
    if(length) TerminalPrint(*rt,std::string_view(prompt,length));
    rt->input_waiter=L;rt->input_reply_ready=false;
    rt->terminal.prompt="input>";rt->terminal.changed();
    return lua_yield(L,0);
}

int lua_table_clone(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_newtable(L);
    int outIdx = lua_gettop(L);
    lua_pushnil(L);
    while (lua_next(L, 1) != 0) {
        // stack: src key value
        lua_pushvalue(L, -2);  // copy key
        lua_pushvalue(L, -2);  // copy value
        lua_rawset(L, outIdx);
        lua_pop(L, 1);  // pop original value, keep key for lua_next
    }
    if (lua_getmetatable(L, 1)) {
        lua_setmetatable(L, outIdx);
    }
    return 1;
}

// Only used if the bundled Luau revision does not already expose these
// native table visitors. A non-nil callback result terminates iteration.
int lua_table_foreach(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_settop(L, 2);
    lua_pushnil(L);
    while (lua_next(L, 1) != 0) {
        lua_pushvalue(L, 2);
        lua_pushvalue(L, -3); // key
        lua_pushvalue(L, -3); // value
        lua_call(L, 2, 1);
        if (!lua_isnil(L, -1)) return 1;
        lua_pop(L, 2); // result and value, keep key
    }
    return 0;
}

int lua_table_foreachi(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_settop(L, 2);
    const auto n = lua_objlen(L, 1);
    for (std::size_t i = 1; i <= n; ++i) {
        lua_pushvalue(L, 2);
        lua_pushinteger(L, static_cast<lua_Integer>(i));
        lua_rawgeti(L, 1, static_cast<int>(i));
        if (lua_isnil(L,-1)) { lua_pop(L,3); break; }
        lua_call(L, 2, 1);
        if (!lua_isnil(L, -1)) return 1;
        lua_pop(L, 1);
    }
    return 0;
}

// GPIO
int lua_gpio_power(lua_State* L) {
    auto* rt = GetRuntime(L);
    const int port = luaL_checkinteger(L, 1);
    const double voltage = luaL_optnumber(L, 2, 0.0);
    const lua_Integer colourValue = luaL_optinteger(L, 3, 0);
    if (port < 1) luaL_error(L, "port must be >=1");
    if (colourValue < 0 || colourValue > 255) luaL_error(L, "gpio colour must be a palette index from 0 to 255");
    const std::uint8_t colour = static_cast<std::uint8_t>(colourValue);

    if (static_cast<std::size_t>(port) > rt->gpio_voltage.size()) {
        rt->gpio_voltage.resize(port, 0.0);
        rt->gpio_colour.resize(port, 0);
    }
    rt->gpio_voltage[port - 1] = voltage;
    rt->gpio_colour[port - 1] = colour;

    bool hasValue = false;
    lua_Integer value[3]{0, 0, 0};
    if (!lua_isnoneornil(L, 4)) {
        hasValue = true;
        if (lua_istable(L, 4)) {
            for (int i = 0; i < 3; ++i) {
                lua_rawgeti(L, 4, i + 1);
                if (!lua_isnil(L, -1)) value[i] = luaL_checkinteger(L, -1);
                lua_pop(L, 1);
            }
        } else {
            value[0] = luaL_checkinteger(L, 4);
            if (!lua_isnoneornil(L, 5)) value[1] = luaL_checkinteger(L, 5);
            if (!lua_isnoneornil(L, 6)) value[2] = luaL_checkinteger(L, 6);
        }
    }

    // Local loopback: enough to emulate wires between bindings in one runtime.
    // Sensor rows are not fabricated; a sent {x,y,z} value becomes rows[1].
    for (const auto& cb : rt->gpio_callbacks) {
        if (cb.port != port) continue;
        lua_getref(rt->L, cb.ref);
        if (!lua_isfunction(rt->L, -1)) { lua_pop(rt->L, 1); continue; }
        lua_pushnumber(rt->L, voltage);
        PushPaletteColor3(rt->L, colour);
        if (hasValue) {
            lua_createtable(rt->L, 1, 0);      // rows
            lua_createtable(rt->L, 3, 0);      // rows[1]
            for (int i = 0; i < 3; ++i) {
                lua_pushinteger(rt->L, value[i]);
                lua_rawseti(rt->L, -2, i + 1);
            }
            lua_rawseti(rt->L, -2, 1);
        } else {
            lua_pushnil(rt->L);
        }
        if (lua_pcall(rt->L, 3, 0, 0) != 0) {
            const char* err = lua_tostring(rt->L, -1);
            RequestScriptStop(rt, err ? err : "gpio callback error");
            lua_pop(rt->L, 1);
            break;
        }
    }
    lua_pushboolean(L, 1);
    return 1;
}

int lua_gpio_connect(lua_State* L) {
    auto* rt = GetRuntime(L);
    int port = luaL_checkinteger(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    lua_pushvalue(L, 3);
    int ref = lua_ref(L, -1);
    rt->gpio_callbacks.push_back(GPIOCallback{port, ref});
    return 0;
}

// control
int lua_control_connect(lua_State* L) {
    auto* rt = GetRuntime(L);
    int port = luaL_checkinteger(L, 2);
    luaL_checktype(L, 3, LUA_TFUNCTION);
    lua_pushvalue(L, 3);
    int ref = lua_ref(L, -1);
    rt->control_callbacks.push_back(ControlCallback{port, ref});
    return 0;
}

// task module
int lua_task_spawn(lua_State* L) {
    auto* rt = GetRuntime(L);
    luaL_checktype(L, 1, LUA_TFUNCTION);
    if (rt && rt->stop_script_requested) return 0;
    if (rt->tasks.size() >= kHardTaskLimit) {
        // spawn/delay may fail with nil when all eight hardware thread slots are used.
        lua_pushnil(L);
        return 1;
    }
    lua_State* thread = lua_newthread(L);         // coroutine object on stack
    lua_pushvalue(L, -1);                         // duplicate coroutine
    int ref = lua_ref(L, -1);                     // store coroutine, pops duplicate
    lua_pushvalue(L, 1);                          // copy function
    lua_xmove(L, thread, 1);                      // move fn to coroutine stack
    try {
        rt->tasks.push_back(Task{thread, false, ref, {}});
    } catch (const std::bad_alloc&) {
        lua_unref(L, ref);
        luaL_error(L, "unable to allocate task storage");
    }
    lua_getref(L, ref);  // return coroutine to caller
    return 1;
}

// task.delay(seconds, callback)
int lua_task_delay(lua_State* L) {
    auto* rt = GetRuntime(L);
    if (lua_type(L,1)!=LUA_TNUMBER) return RawError(L,"task.delay expects a number of seconds");
    double sec = lua_tonumber(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    if (rt && rt->stop_script_requested) return 0;
    if (!std::isfinite(sec) || sec > kMaxWaitSeconds) {
        luaL_error(L, "task delay must be finite and no greater than 24 hours");
    }
    if (rt->tasks.size() >= kHardTaskLimit) {
        // spawn/delay may fail with nil when all eight hardware thread slots are used.
        lua_pushnil(L);
        return 1;
    }

    lua_State* thread = lua_newthread(L);
    lua_pushvalue(L, -1);
    int ref = lua_ref(L, -1);

    // Move callback into its own coroutine. Scheduler will resume it after delay.
    lua_pushvalue(L, 2);
    lua_xmove(L, thread, 1);

    CpuSchedule cpu;
    cpu.suspend_until(SDL_GetTicksNS(), static_cast<Uint64>(std::ceil(std::max(0.0, sec) * 1e9)), false);
    try {
        rt->tasks.push_back(Task{thread, false, ref, cpu});
    } catch (const std::bad_alloc&) {
        lua_unref(L, ref);
        luaL_error(L, "unable to allocate task storage");
    }
    lua_getref(L, ref);
    return 1;
}

int lua_task_cancel(lua_State* L) {
    auto* rt = GetRuntime(L);
    if (lua_type(L,1)!=LUA_TTHREAD) { PushFormatted(L,"invalid argument #1 to 'cancel' (thread expected, got %s)",lua_typename(L,lua_type(L,1))); lua_error(L); return 0; }
    lua_State* thr = lua_tothread(L, 1);
    for (auto& t : rt->tasks) {
        if (t.thread == thr) t.cancelled = true;
    }
    return 0;
}

int lua_task_wait(lua_State* L) { return lua_wait(L); }

void PushControlState(lua_State* L, const Vec2& joy, bool a, bool b, bool start, bool select) {
    lua_createtable(L, 0, 5);
    PushVec2(L, joy);
    lua_setfield(L, -2, "Joystick");
    lua_pushboolean(L, a);
    lua_setfield(L, -2, "ButtonA");
    lua_pushboolean(L, b);
    lua_setfield(L, -2, "ButtonB");
    lua_pushboolean(L, start);
    lua_setfield(L, -2, "ButtonStart");
    lua_pushboolean(L, select);
    lua_setfield(L, -2, "ButtonSelect");
}

void FireControlCallbacks(Runtime& rt, int port, const std::string& type, lua_Number value1, lua_Number value2,
                          bool btnval) {
    if (!rt.L) return;
    // Callbacks can register new listeners. Dispatch a stable snapshot.
    const auto callbacks = rt.control_callbacks;
    for (const auto& cb : callbacks) {
        if (rt.stop_script_requested) break;
        if (cb.port != port) continue;
        lua_getref(rt.L, cb.ref);  // callback fn
        if (!lua_isfunction(rt.L, -1)) {
            lua_pop(rt.L, 1);
            continue;
        }

        lua_pushstring(rt.L, type.c_str());
        if (type == "Joystick") {
            Vec2 joy{static_cast<float>(value1), static_cast<float>(value2)};
            PushVec2(rt.L, joy);
            if (lua_pcall(rt.L, 2, 0, 0) != 0) {
                const char* err = lua_tostring(rt.L, -1);
                RequestScriptStop(&rt, err ? err : "control callback error");
                lua_pop(rt.L, 1);
            }
        } else if (type == "Keyboard") {
            lua_pushboolean(rt.L, btnval);  // pressed
            PushEnumKeyCodeObject(rt.L, static_cast<int>(value1));
            lua_pushstring(rt.L, "emulator");
            if (lua_pcall(rt.L, 4, 0, 0) != 0) {
                const char* err = lua_tostring(rt.L, -1);
                RequestScriptStop(&rt, err ? err : "control callback error");
                lua_pop(rt.L, 1);
            }
        } else {
            lua_pushboolean(rt.L, btnval);
            if (lua_pcall(rt.L, 2, 0, 0) != 0) {
                const char* err = lua_tostring(rt.L, -1);
                RequestScriptStop(&rt, err ? err : "control callback error");
                lua_pop(rt.L, 1);
            }
        }
    }
}

void RegisterMetatables(lua_State* L) {
    // Vector2
    luaL_newmetatable(L, "Vector2MT");
    lua_pushcfunction(L, lua_vector2_index, "vector2_index_mt");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, lua_vector2_newindex, "vector2_newindex_mt");
    lua_setfield(L, -2, "__newindex");
    lua_pushcfunction(L, lua_vector2_add, "vector2_add");
    lua_setfield(L, -2, "__add");
    lua_pushcfunction(L, lua_vector2_sub, "vector2_sub");
    lua_setfield(L, -2, "__sub");
    lua_pushcfunction(L, lua_vector2_mul, "vector2_mul");
    lua_setfield(L, -2, "__mul");
    lua_pushcfunction(L, lua_vector2_div, "vector2_div");
    lua_setfield(L, -2, "__div");
    lua_pushcfunction(L, lua_vector2_unm, "vector2_unm");
    lua_setfield(L, -2, "__unm");
    lua_pushcfunction(L, lua_vector2_tostring, "vector2_tostring");
    lua_setfield(L, -2, "__tostring");
    lua_pop(L, 1);

    // Texture
    luaL_newmetatable(L, "TextureMT");
    lua_pushcfunction(L, lua_texture_setpixels, "texture_setpixels");
    lua_setfield(L, -2, "SetPixels");
    lua_pushcfunction(L, lua_texture_setpixel, "texture_setpixel");
    lua_setfield(L, -2, "SetPixel");
    lua_pushcfunction(L, lua_texture_getpixel, "texture_getpixel");
    lua_setfield(L, -2, "GetPixel");
    lua_pushcfunction(L, lua_texture_fill, "texture_fill");
    lua_setfield(L, -2, "Fill");
    lua_pushcfunction(L, lua_texture_destroy, "texture_destroy");
    lua_setfield(L, -2, "Destroy");
    lua_pushvalue(L, -1);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 1);

    // Sprite
    luaL_newmetatable(L, "SpriteMT");
    lua_pushcfunction(L, lua_sprite_clone, "sprite_clone");
    lua_setfield(L, -2, "Clone");
    lua_pushcfunction(L, lua_sprite_destroy, "sprite_destroy");
    lua_setfield(L, -2, "Destroy");
    lua_pushcfunction(L, lua_sprite_index, "sprite_index");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, lua_sprite_newindex, "sprite_newindex");
    lua_setfield(L, -2, "__newindex");
    lua_pop(L, 1);
}

}  // namespace

void RegisterBindings(Runtime& rt) {
    lua_State* L = rt.L;
    luaL_openlibs(L);

    // These Luau libraries are not present on a stock Commodiesel. Keep the
    // engine's private scheduler implementation, but do not expose its library.
    constexpr const char* unsupportedGlobals[] = {
        "debug", "buffer", "coroutine", "select", "unpack", "xpcall", "loadstring", "dofile",
        "setmetatable", "getmetatable", "rawget", "rawset", "rawequal", "getfenv", "setfenv",
        "game", "workspace", "Instance", "script", "_G", "io", "package",
        "collectgarbage", "loadfile"};
    for (const char* name : unsupportedGlobals) {
        lua_pushnil(L);
        lua_setglobal(L, name);
    }

    // Roblox compatibility: Luau can miss table.clone depending on build flags.
    lua_getglobal(L, "table");
    if (lua_istable(L, -1)) {
        lua_getfield(L, -1, "clone");
        const bool missingClone = lua_isnil(L, -1);
        lua_pop(L, 1);
        if (missingClone) {
            lua_pushcfunction(L, lua_table_clone, "table_clone");
            lua_setfield(L, -2, "clone");
        }
        lua_getfield(L, -1, "foreach");
        const bool missingForeach = lua_isnil(L, -1);
        lua_pop(L, 1);
        if (missingForeach) {
            lua_pushcfunction(L, lua_table_foreach, "table_foreach");
            lua_setfield(L, -2, "foreach");
        }
        lua_getfield(L, -1, "foreachi");
        const bool missingForeachi = lua_isnil(L, -1);
        lua_pop(L, 1);
        if (missingForeachi) {
            lua_pushcfunction(L, lua_table_foreachi, "table_foreachi");
            lua_setfield(L, -2, "foreachi");
        }
    }
    lua_pop(L, 1);
    lua_callbacks(L)->userdata = &rt;
    lua_callbacks(L)->interrupt = HostInterrupt;
    RegisterMetatables(L);

    // Internal compiler-inserted throttle. Source instrumentation retains
    // Luau control-flow semantics and only calls this at chargeable sites.
    lua_pushcfunction(L, lua_cd_cycle, "__cd_cycle");
    lua_setglobal(L, "__cd_cycle");
    lua_pushcfunction(L, lua_cd_pace, "__cd_pace");
    lua_setglobal(L, "__cd_pace");

    // Globals
    lua_pushcfunction(L, lua_stop, "stop");
    lua_setglobal(L, "stop");
    lua_pushcfunction(L, lua_beep, "beep");
    lua_setglobal(L, "beep");
    lua_pushcfunction(L, lua_wait, "wait");
    lua_setglobal(L, "wait");
    lua_pushcfunction(L, lua_print, "print");
    lua_setglobal(L, "print");

    // vector2
    lua_newtable(L);
    lua_pushcfunction(L, lua_vector2_new_ud, "vector2_new");
    lua_setfield(L, -2, "new");
    // constants
    auto pushConst = [&](float x, float y, const char* name) {
        auto* v = static_cast<Vec2*>(lua_newuserdata(L, sizeof(Vec2)));
        v->x = x;
        v->y = y;
        luaL_getmetatable(L, "Vector2MT");
        lua_setmetatable(L, -2);
        lua_setfield(L, -2, name);
    };
    pushConst(0, 0, "zero");
    pushConst(1, 0, "xAxis");
    pushConst(0, 1, "yAxis");
    lua_setglobal(L, "vector2");

    // Roblox-like Vector2 alias
    lua_newtable(L);
    lua_pushcfunction(L, lua_vector2_new_ud, "Vector2_new");
    lua_setfield(L, -2, "new");
    pushConst(0, 0, "zero");
    pushConst(1, 0, "xAxis");
    pushConst(0, 1, "yAxis");
    lua_setglobal(L, "Vector2");

    // Enum / Enum.KeyCode / Enum.UserInputType
    lua_newtable(L);  // Enum
    lua_newtable(L);  // KeyCode
    lua_newtable(L);  // keycodeById cache
    auto setkc = [&](const char* name, int v) {
        lua_newtable(L);                  // enum object
        lua_pushstring(L, name);
        lua_setfield(L, -2, "Name");
        lua_pushinteger(L, v);
        lua_setfield(L, -2, "Value");
        SetReadOnlyTable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, -4, name);        // KeyCode.<name> = enum object
        lua_rawseti(L, -2, v);            // keycodeById[v] = enum object (consumes top)
    };
    setkc("W", KC_W);
    setkc("A", KC_A);
    setkc("S", KC_S);
    setkc("D", KC_D);
    setkc("Q", KC_Q);
    setkc("Up", KC_Up);
    setkc("Down", KC_Down);
    setkc("Left", KC_Left);
    setkc("Right", KC_Right);
    setkc("Tab", KC_Tab);
    setkc("Z", KC_Z);
    setkc("X", KC_X);
    setkc("Space", KC_Space);
    setkc("R", KC_R);
    setkc("Return", KC_Return);
    setkc("KeypadEnter", KC_KeypadEnter);
    setkc("Backspace", KC_Backspace);
    setkc("T", KC_T);
    setkc("F", KC_F);
    setkc("G", KC_G);
    setkc("H", KC_H);
    setkc("E", KC_E);
    setkc("Escape", KC_Escape);
    setkc("L", KC_L);
    setkc("I", KC_I);
    setkc("K", KC_K);
    setkc("J", KC_J);
    setkc("U", KC_U);
    setkc("B", KC_B);
    setkc("C", KC_C);
    setkc("M", KC_M);
    setkc("N", KC_N);
    setkc("O", KC_O);
    setkc("P", KC_P);
    setkc("V", KC_V);
    setkc("Y", KC_Y);
    lua_pushvalue(L, -1);                 // duplicate keycodeById cache
    lua_setfield(L, LUA_REGISTRYINDEX, "__enum_keycode_by_id");
    lua_pop(L, 1);                        // pop keycodeById cache
    lua_setfield(L, -2, "KeyCode");
    lua_newtable(L);                      // UserInputType
    lua_newtable(L);                      // UserInputType.Keyboard
    lua_pushstring(L, "Keyboard");
    lua_setfield(L, -2, "Name");
    lua_pushinteger(L, 1);
    lua_setfield(L, -2, "Value");
    SetReadOnlyTable(L);
    lua_setfield(L, -2, "Keyboard");
    lua_setfield(L, -2, "UserInputType");
    lua_setglobal(L, "Enum");

    // color3
    lua_newtable(L);
    lua_pushcfunction(L, lua_color3_new, "color3_new");
    lua_setfield(L, -2, "new");
    lua_pushcfunction(L, lua_color3_from_palette, "color3_fromPalette");
    lua_setfield(L, -2, "fromPalette");
    lua_setglobal(L, "color3");
    lua_getglobal(L, "color3");
    lua_setglobal(L, "Color3");

    // vector3
    lua_newtable(L);
    lua_pushcfunction(L, lua_vector3_new, "vector3_new");
    lua_setfield(L, -2, "new");
    lua_setglobal(L, "vector3");
    lua_getglobal(L, "vector3");
    lua_setglobal(L, "Vector3");

    // texture
    lua_newtable(L);
    lua_pushcfunction(L, lua_texture_new, "texture_new");
    lua_setfield(L, -2, "new");
    lua_setglobal(L, "texture");

    // sprite
    lua_newtable(L);
    lua_pushcfunction(L, lua_sprite_new, "sprite_new");
    lua_setfield(L, -2, "new");
    lua_setglobal(L, "sprite");

    // render
    lua_newtable(L);
    lua_newtable(L);
    lua_pushcfunction(L, lua_render_index, "render_index");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, lua_render_newindex, "render_newindex");
    lua_setfield(L, -2, "__newindex");
    lua_setmetatable(L, -2);
    lua_setglobal(L, "render");

    // sound
    lua_newtable(L);
    lua_pushcfunction(L, lua_sound_play, "sound_play");
    lua_setfield(L, -2, "Play");
    lua_pushcfunction(L, lua_sound_play, "sound_play");
    lua_setfield(L, -2, "play");  // alias for lowercase
    lua_pushcfunction(L, lua_sound_mod, "sound_mod");
    lua_setfield(L, -2, "Mod");
    lua_pushcfunction(L, lua_sound_mod, "sound_mod");
    lua_setfield(L, -2, "mod");   // alias for lowercase
    lua_pushcfunction(L, lua_sound_setsample, "sound_setsample");
    lua_setfield(L, -2, "SetSample");
    lua_pushcfunction(L, lua_sound_setsample, "sound_setsample");
    lua_setfield(L, -2, "setsample");  // alias
    lua_setglobal(L, "sound");

    // os module
    lua_getglobal(L, "os");
    // Do not expose host OS execution, host environment, host filesystem, etc.
    for (const char* forbidden : {"execute", "exit", "remove", "rename", "tmpname", "setlocale", "getenv"}) {
        lua_pushnil(L);
        lua_setfield(L, -2, forbidden);
    }
    lua_pushcfunction(L, lua_os_makefile, "os_makefile");
    lua_setfield(L, -2, "makefile");
    lua_pushcfunction(L, lua_os_readfile, "os_readfile");
    lua_setfield(L, -2, "readfile");
    lua_pushcfunction(L, lua_os_deletefile, "os_deletefile");
    lua_setfield(L, -2, "deletefile");
    lua_pushcfunction(L, lua_os_isdir, "os_isdir");
    lua_setfield(L, -2, "isdir");
    lua_pushcfunction(L, lua_os_makedir, "os_makedir");
    lua_setfield(L, -2, "makedir");
    lua_pushcfunction(L, lua_os_listfiles, "os_listfiles");
    lua_setfield(L, -2, "listfiles");
    lua_pushcfunction(L, lua_os_getdir, "os_getdir");
    lua_setfield(L, -2, "getdir");
    lua_pushcfunction(L, lua_os_setdir, "os_setdir");
    lua_setfield(L, -2, "setdir");
    lua_pushcfunction(L, lua_os_getenv, "os_getenv");
    lua_setfield(L, -2, "getenv");
    lua_pushcfunction(L, lua_os_setenv, "os_setenv");
    lua_setfield(L, -2, "setenv");
    lua_pushcfunction(L, lua_os_env, "os_env");
    lua_setfield(L, -2, "env");
    lua_pushcfunction(L, lua_os_turbo, "os_turbo");
    lua_setfield(L, -2, "turbo");
    lua_pushcfunction(L, lua_os_clock, "os_clock");
    lua_setfield(L, -2, "clock");
    lua_pushcfunction(L, lua_os_gettime, "os_gettime");
    lua_setfield(L, -2, "gettime");
    lua_pushcfunction(L, lua_os_getclock, "os_getclock");
    lua_setfield(L, -2, "getclock");
    lua_pushcfunction(L, lua_os_cls, "os_cls");
    lua_setfield(L, -2, "cls");
    lua_pushcfunction(L, lua_os_setline, "os_setline");
    lua_setfield(L, -2, "setline");
    lua_pushcfunction(L, lua_os_input, "os_input");
    lua_setfield(L, -2, "input");
    lua_pop(L, 1);

    // gpio
    lua_newtable(L);
    lua_pushcfunction(L, lua_gpio_power, "gpio_power");
    lua_setfield(L, -2, "Power");
    lua_pushcfunction(L, lua_gpio_power, "gpio_power");
    lua_setfield(L, -2, "power");
    lua_pushcfunction(L, lua_gpio_connect, "gpio_connect");
    lua_setfield(L, -2, "Connect");
    lua_setglobal(L, "gpio");

    // control
    lua_newtable(L);
    lua_pushcfunction(L, lua_control_connect, "control_connect");
    lua_setfield(L, -2, "Connect");
    PushControlState(L, rt.control_joy[0], rt.control_a[0], rt.control_b[0], rt.control_start[0],
                     rt.control_select[0]);
    lua_rawseti(L, -2, 1);
    PushControlState(L, rt.control_joy[1], rt.control_a[1], rt.control_b[1], rt.control_start[1],
                     rt.control_select[1]);
    lua_rawseti(L, -2, 2);
    lua_setglobal(L, "control");

    // task
    lua_newtable(L);
    lua_pushcfunction(L, lua_task_spawn, "task_spawn");
    lua_setfield(L, -2, "spawn");
    lua_pushcfunction(L, lua_task_cancel, "task_cancel");
    lua_setfield(L, -2, "cancel");
    lua_pushcfunction(L, lua_task_wait, "task_wait");
    lua_setfield(L, -2, "wait");
    lua_pushcfunction(L, lua_task_delay, "task_delay");
    lua_setfield(L, -2, "delay");
    lua_setglobal(L, "task");
    // global aliases for Roblox-style APIs
    lua_getglobal(L, "task");
    lua_getfield(L, -1, "spawn");
    lua_setglobal(L, "spawn");
    lua_getfield(L, -1, "delay");
    lua_setglobal(L, "delay");
    lua_pop(L, 1);  // pop task table

    lua_pushcfunction(L, lua_load_source, "load");
    lua_setglobal(L, "load");

    // filesystem-backed require
    lua_pushcfunction(L, lua_require_fs, "require_loader");
    lua_setglobal(L, "__cd_require_loader");
    const auto wrapper = Luau::compile(R"lua(
        local loader = __cd_require_loader
        return function(name)
            local module = loader(name)
            local results = table.pack(module())
            if results.n == 0 then return true end
            return results[1]
        end
    )lua");
    if (luau_load(L, "=require", wrapper.data(), wrapper.size(), 0) != 0 ||
        lua_pcall(L, 0, 1, 0) != 0) {
        const char* error = lua_tostring(L, -1);
        throw std::runtime_error(error ? error : "cannot initialize require");
    }
    lua_setglobal(L, "require");
    lua_pushnil(L);
    lua_setglobal(L, "__cd_require_loader");


}

static inline float SamplePulse(AudioChannel& ch, double& phase, double sample_rate) {
    const double targetGain = (ch.active && ch.freq > 0.0 && ch.volume > 0.0) ? ch.volume : 0.0;
    const double atk = 1.0 - std::exp(-1.0 / (sample_rate * 0.0024));
    const double rel = 1.0 - std::exp(-1.0 / (sample_rate * 0.0110));
    ch.gain += (targetGain - ch.gain) * ((targetGain > ch.gain) ? atk : rel);
    if (!ch.active && ch.gain < 1e-5) return 0.0f;

    if (ch.ttl_samples == 0) ch.active = false;
    if (ch.freq <= 0.0) return 0.0f;

    const double dt = ch.freq / sample_rate;
    phase += dt;
    if (phase >= 1.0) phase -= std::floor(phase);

    // Band-limit the pulse edges so the result is less sharp/aliasy.
    double s = (phase < ch.duty) ? 1.0 : -1.0;
    s += PolyBlep(phase, dt);
    double edge = phase - ch.duty;
    if (edge < 0.0) edge += 1.0;
    s -= PolyBlep(edge, dt);
    s = (s + 1.0) * 0.5;
    s = OnePoleLowpass(s, ch.filter1, std::clamp(ch.freq * 12.5, 3600.0, 13000.0), sample_rate);
    if (ch.ttl_samples > 0) --ch.ttl_samples;
    return static_cast<float>(s * std::clamp(ch.gain, 0.0, 2.0));
}

static inline float SampleTriangle(AudioChannel& ch, double& phase, double sample_rate) {
    const double targetGain = (ch.active && ch.freq > 0.0 && ch.volume > 0.0) ? ch.volume : 0.0;
    const double atk = 1.0 - std::exp(-1.0 / (sample_rate * 0.0040));
    const double rel = 1.0 - std::exp(-1.0 / (sample_rate * 0.0120));
    ch.gain += (targetGain - ch.gain) * ((targetGain > ch.gain) ? atk : rel);
    if (!ch.active && ch.gain < 1e-5) return 0.0f;

    if (ch.ttl_samples == 0) ch.active = false;
    if (ch.freq <= 0.0) return 0.0f;

    phase += ch.freq / sample_rate;
    if (phase >= 1.0) phase -= std::floor(phase);
    double s = phase < 0.5 ? (phase * 2.0) : (2.0 - phase * 2.0);
    s = OnePoleLowpass(s, ch.filter1, std::clamp(ch.freq * 7.2, 1400.0, 6500.0), sample_rate);
    if (ch.ttl_samples > 0) --ch.ttl_samples;
    return static_cast<float>(s * std::clamp(ch.gain, 0.0, 2.0));
}

static inline float SampleNoise(AudioChannel& ch, std::uint16_t& lfsr, double sample_rate, double& accum) {
    const double targetGain = (ch.active && ch.freq > 0.0 && ch.volume > 0.0) ? ch.volume : 0.0;
    const double atk = 1.0 - std::exp(-1.0 / (sample_rate * 0.0024));
    const double rel = 1.0 - std::exp(-1.0 / (sample_rate * 0.0105));
    ch.gain += (targetGain - ch.gain) * ((targetGain > ch.gain) ? atk : rel);
    if (!ch.active && ch.gain < 1e-5) return 0.0f;

    if (ch.ttl_samples == 0) ch.active = false;
    if (ch.freq <= 0.0) return 0.0f;

    // Channel 4 in the reference captures has more hiss and less dull low-mid rumble than the
    // earlier pass, so keep the shift clock higher and the filtering much looser here.
    double noiseClock = std::clamp(ch.freq * 7.0, 380.0, sample_rate * 0.30);
    accum += noiseClock / sample_rate;
    const int tap = ch.noise_short ? 6 : 1;
    while (accum >= 1.0) {
        accum -= 1.0;
        bool bit = ((lfsr ^ (lfsr >> tap)) & 1) != 0;
        lfsr = (lfsr >> 1) | (static_cast<std::uint16_t>(bit) << 14);
    }
    double s = (lfsr & 1) ? 0.0 : 1.0;
    s = OnePoleLowpass(s, ch.filter1, std::clamp(noiseClock * 1.90, 2400.0, 12000.0), sample_rate);
    s = OnePoleLowpass(s, ch.filter2, std::clamp(noiseClock * 0.95, 1400.0, 7200.0), sample_rate);
    if (ch.ttl_samples > 0) --ch.ttl_samples;
    return static_cast<float>(s * std::clamp(ch.gain, 0.0, 2.0));
}

void AudioCallback(void* userdata, SDL_AudioStream* stream, int additional_amount, int total_amount) {
    auto* rt = static_cast<Runtime*>(userdata);
    (void)total_amount;
    const int samples = additional_amount / static_cast<int>(sizeof(float));
    if (samples <= 0) return;
    auto& out=rt->audio_scratch;out.resize(static_cast<std::size_t>(samples));
    const auto& a=rt->audio;
    const auto silent=[](const AudioChannel& c){return !c.active&&c.gain==0.0;};
    const bool idle=silent(a.pulse1)&&silent(a.pulse2)&&silent(a.triangle)&&silent(a.noise)&&
        a.hp1_prev_in==0.0&&a.hp1_prev_out==0.0&&a.hp2_prev_in==0.0&&a.hp2_prev_out==0.0&&
        a.lp_out==0.0&&a.body_lp==0.0&&a.treble_lp==0.0&&a.noise_tone_lp==0.0&&a.air_lp==0.0;
    if(idle)std::fill(out.begin(),out.end(),0.0f);
    else for (int i = 0; i < samples; ++i) {
        // Channel amplitudes tuned for Commodiesel-like balance.
        double p1 = SamplePulse(rt->audio.pulse1, rt->audio.phase_p1, rt->sample_rate) * 15.0;
        double p2 = SamplePulse(rt->audio.pulse2, rt->audio.phase_p2, rt->sample_rate) * 15.0;
        double tri = SampleTriangle(rt->audio.triangle, rt->audio.phase_tri, rt->sample_rate) * 15.0 * 1.05;
        double noi = SampleNoise(rt->audio.noise, rt->audio.lfsr, rt->sample_rate, rt->audio.noise_accum) * 15.0 * 0.75;

        // Nonlinear mixer approximation (without sample channel).
        double pulse_mix = 0.0;
        double pulse_sum = (p1 + p2) * 1.10;
        if (pulse_sum > 0.0) {
            pulse_mix = 95.88 / ((8128.0 / pulse_sum) + 100.0);
        }
        double tnd_mix = 0.0;
        double tnd_denom = (tri / 8227.0) + ((noi * 0.85) / 12241.0);
        if (tnd_denom > 0.0) {
            tnd_mix = 159.79 / ((1.0 / tnd_denom) + 100.0);
        }
        double x = pulse_mix + (tnd_mix * 1.06);

        // Console-style output filter shape:
        // HP 90Hz -> HP 440Hz -> LP 14kHz
        double dt = 1.0 / rt->sample_rate;
        constexpr double kPi = 3.14159265358979323846;
        auto highpass = [dt, kPi](double in, double& prev_in, double& prev_out, double cutoff) {
            double rc = 1.0 / (2.0 * kPi * cutoff);
            double a = rc / (rc + dt);
            double outv = a * (prev_out + in - prev_in);
            prev_in = in;
            prev_out = outv;
            return outv;
        };
        auto lowpass = [dt, kPi](double in, double& state, double cutoff) {
            double rc = 1.0 / (2.0 * kPi * cutoff);
            double a = dt / (rc + dt);
            state += a * (in - state);
            return state;
        };

        double noi_norm = noi / 15.0;
        double noise_tone = lowpass(noi_norm, rt->audio.noise_tone_lp, 1800.0);
        double noise_air = noi_norm - noise_tone;
        x += noise_air * 0.00;

        x = highpass(x, rt->audio.hp1_prev_in, rt->audio.hp1_prev_out, 20.0);
        x = highpass(x, rt->audio.hp2_prev_in, rt->audio.hp2_prev_out, 65.0);
        x = lowpass(x, rt->audio.lp_out, 15500.0);
        double body = lowpass(x, rt->audio.body_lp, 170.0);
        double presenceBase = lowpass(x, rt->audio.treble_lp, 1850.0);
        double airBase = lowpass(x, rt->audio.air_lp, 5000.0);
        double presence = presenceBase - body;
        double air = x - airBase;
        x = x * 0.42 + body * 0.72 - presence * 0.18 + air * 0.55;

        // Keep rounded saturation, but back off the mid-heavy compression from the last pass.
        double y = std::tanh(x * 0.62) * 0.32;
        out[i] = static_cast<float>(std::clamp(y, -1.0, 1.0));
    }
    if (rt->audio_dump_enabled) {
        rt->audio_dump_samples.insert(rt->audio_dump_samples.end(), out.begin(), out.end());
    }
    SDL_PutAudioStreamData(stream, out.data(), samples * static_cast<int>(sizeof(float)));
}

void PumpEvents(Runtime& rt) {
    SDL_Event e;
    while (rt.running) {
        if (!rt.deferred_keyboard_events.empty()) {
            e = rt.deferred_keyboard_events.front();
            rt.deferred_keyboard_events.pop_front();
        } else if (!SDL_PollEvent(&e)) {
            break;
        }
        if (HandleTerminalEvent(rt,e)) continue;
        if (e.type == SDL_EVENT_QUIT) {
            rt.running = false;
        } else if(e.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED && rt.window && e.window.windowID==SDL_GetWindowID(rt.window)) {
            RequestScriptStop(&rt,"stopped");
        } else if (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP) {
            if(!rt.window || e.key.windowID!=SDL_GetWindowID(rt.window)) continue;
            bool pressed = (e.type == SDL_EVENT_KEY_DOWN);
            if(e.key.key==SDLK_ESCAPE){
                if(pressed&&!e.key.repeat)RequestScriptStop(&rt,"stopped");
                continue;
            }
            if (pressed && (e.key.key == SDLK_F10 ||
                            (e.key.key == 'c' && (e.key.mod & SDL_KMOD_CTRL)))) {
                RequestScriptStop(&rt, "stopped");
                continue;
            }
            if (pressed && e.key.key == SDLK_F11 && rt.window) {
                const bool isFullscreen = (SDL_GetWindowFlags(rt.window) & SDL_WINDOW_FULLSCREEN) != 0;
                SDL_SetWindowFullscreen(rt.window, !isFullscreen);
                continue;
            }
            int kc = 0;
            switch (e.key.key) {
                case 'w': kc = KC_W; break;
                case 'a': kc = KC_A; break;
                case 's': kc = KC_S; break;
                case 'd': kc = KC_D; break;
                case 'q': kc = KC_Q; break;
                case 't': kc = KC_T; break;
                case 'f': kc = KC_F; break;
                case 'g': kc = KC_G; break;
                case 'h': kc = KC_H; break;
                case 'e': kc = KC_E; break;
                case 'l': kc = KC_L; break;
                case 'i': kc = KC_I; break;
                case 'k': kc = KC_K; break;
                case 'j': kc = KC_J; break;
                case 'u': kc = KC_U; break;
                case 'b': kc = KC_B; break;
                case 'c': kc = KC_C; break;
                case 'm': kc = KC_M; break;
                case 'n': kc = KC_N; break;
                case 'o': kc = KC_O; break;
                case 'p': kc = KC_P; break;
                case 'v': kc = KC_V; break;
                case 'y': kc = KC_Y; break;
                case SDLK_UP: kc = KC_Up; break;
                case SDLK_DOWN: kc = KC_Down; break;
                case SDLK_LEFT: kc = KC_Left; break;
                case SDLK_RIGHT: kc = KC_Right; break;
                case SDLK_TAB: kc = KC_Tab; break;
                case 'z': kc = KC_Z; break;
                case 'x': kc = KC_X; break;
                case SDLK_SPACE: kc = KC_Space; break;
                case 'r': kc = KC_R; break;
                case SDLK_RETURN: kc = KC_Return; break;
                case SDLK_KP_ENTER: kc = KC_KeypadEnter; break;
                case SDLK_BACKSPACE: kc = KC_Backspace; break;
                default: break;
            }
            if (kc != 0) {
                FireControlCallbacks(rt, 0, "Keyboard", kc, 0, pressed);
            }
        }
    }
}

void RenderFrame(Runtime& rt) {
    if (!rt.renderer || !rt.framebuf) return;
    if (rt.fb_width <= 0 || rt.fb_height <= 0 || rt.fb_width > kMaxFramebufferWidth ||
        rt.fb_height > kMaxFramebufferHeight) {
        RequestScriptStop(&rt, "invalid framebuffer dimensions");
        return;
    }

    int outW = rt.fb_width;
    int outH = rt.fb_height;
    if (!SDL_GetRenderOutputSize(rt.renderer, &outW, &outH) || outW <= 0 || outH <= 0) return;

    // Keep Commodiesel pixels crisp.  At normal window sizes this becomes an
    // exact integer scale; very small user-resized windows may use a fractional
    // scale, still with nearest-neighbour texture sampling.
    float presentationScale = std::min(
        static_cast<float>(outW) / static_cast<float>(rt.fb_width),
        static_cast<float>(outH) / static_cast<float>(rt.fb_height));
    if (presentationScale <= 0.0f || !std::isfinite(presentationScale)) return;
    if (presentationScale >= 1.0f) presentationScale = std::floor(presentationScale);

    const SDL_FRect screenRect{
        (static_cast<float>(outW) - static_cast<float>(rt.fb_width) * presentationScale) * 0.5f,
        (static_cast<float>(outH) - static_cast<float>(rt.fb_height) * presentationScale) * 0.5f,
        static_cast<float>(rt.fb_width) * presentationScale,
        static_cast<float>(rt.fb_height) * presentationScale};

    // Clear the entire output before clipping so resized/windowed margins stay black.
    SDL_SetRenderClipRect(rt.renderer, nullptr);
    SDL_SetRenderDrawColor(rt.renderer, 0, 0, 0, 255);
    SDL_RenderClear(rt.renderer);

    const std::uint32_t bg = rt.render.graphics ? PaletteIndexToARGB(rt.render.graphicsbg) : 0u;
    SDL_SetRenderDrawColor(rt.renderer, static_cast<Uint8>((bg >> 16) & 0xFFu),
                           static_cast<Uint8>((bg >> 8) & 0xFFu), static_cast<Uint8>(bg & 0xFFu), 255);
    SDL_RenderFillRect(rt.renderer, &screenRect);

    // Sprites beyond the logical framebuffer must not spill into letterbox bars.
    // The screenRect is already centered in the actual SDL output dimensions.
    const SDL_Rect framebufferClip{
        static_cast<int>(std::floor(screenRect.x)),
        static_cast<int>(std::floor(screenRect.y)),
        static_cast<int>(std::ceil(screenRect.w)),
        static_cast<int>(std::ceil(screenRect.h))};
    SDL_SetRenderClipRect(rt.renderer, &framebufferClip);

    // Text is composited above the graphics background and below opaque sprite pixels.
    // Palette index zero in textbg preserves the graphics background through empty pixels.
    DrawTerminalOverlay(rt,screenRect);
    if(!rt.render.graphics) {
        SDL_SetRenderClipRect(rt.renderer,nullptr);
        SDL_RenderPresent(rt.renderer);
        return;
    }

    // Reuse one vector every frame rather than allocating a fresh draw list.
    rt.draw_scratch.clear();
    if (rt.draw_scratch.capacity() < rt.sprites.size()) rt.draw_scratch.reserve(rt.sprites.size());
    for (auto& holder : rt.sprites) {
        Sprite* sp = holder.get();
        if (sp && sp->visible && sp->tex && sp->tex->id != 0 && sp->opacity > 0.0f) {
            rt.draw_scratch.push_back(sp);
        }
    }
    std::sort(rt.draw_scratch.begin(), rt.draw_scratch.end(), [](const Sprite* a, const Sprite* b) {
        if (a->zindex != b->zindex) return a->zindex < b->zindex;
        return a->id < b->id;
    });

    auto ensureTextureUploaded = [&](Texture* tex) -> bool {
        if (!tex || tex->w <= 0 || tex->h <= 0) return false;
        const std::size_t count = static_cast<std::size_t>(tex->w) * static_cast<std::size_t>(tex->h);
        if (tex->pixels.size() < count || count > 8u * 128u) return false;

        if (!tex->gpu) {
            tex->gpu = SDL_CreateTexture(rt.renderer, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STREAMING, tex->w, tex->h);
            if (!tex->gpu) return false;
            SDL_SetTextureScaleMode(tex->gpu, SDL_SCALEMODE_NEAREST);
            SDL_SetTextureBlendMode(tex->gpu, SDL_BLENDMODE_BLEND);
            tex->dirty = true;
        }
        if (!tex->dirty) return tex->uploaded_once;
        if (tex->dirty_rows.size() != static_cast<std::size_t>(tex->h)) return false;

        // Commodiesel sends changed texture rows rather than uploading the whole
        // framebuffer. Keep the 2048-pixel-per-frame limit shared by every texture.
        std::array<std::uint32_t,8u*128u> upload;
        for (int row=0;row<tex->h;) {
            if(!tex->dirty_rows[static_cast<std::size_t>(row)]){++row;continue;}
            const int budget=rt.upload_pixels_left/tex->w;
            if(budget<=0)break;
            int end=row+1;
            while(end<tex->h&&end-row<budget&&tex->dirty_rows[static_cast<std::size_t>(end)])++end;
            const int count=(end-row)*tex->w;
            for(int i=0;i<count;++i)upload[static_cast<std::size_t>(i)]=PaletteIndexToARGB(tex->pixels[static_cast<std::size_t>(row*tex->w+i)]);
            const SDL_Rect region{0,row,tex->w,end-row};
            if(!SDL_UpdateTexture(tex->gpu,&region,upload.data(),tex->w*static_cast<int>(sizeof(std::uint32_t))))return false;
            std::fill(tex->dirty_rows.begin()+row,tex->dirty_rows.begin()+end,0);
            rt.upload_pixels_left-=count;row=end;
        }
        tex->dirty = std::any_of(tex->dirty_rows.begin(), tex->dirty_rows.end(),
                                 [](std::uint8_t d) { return d != 0; });
        if (!tex->dirty) tex->uploaded_once = true;
        return tex->uploaded_once;
    };

    for (Sprite* sp : rt.draw_scratch) {
        if (!IsBoundedVec2(sp->position, kMaxSpriteCoordinate) ||
            !IsBoundedVec2(sp->offset, kMaxSpriteCoordinate) ||
            !IsBoundedVec2(sp->scale, kMaxSpriteScale) ||
            !IsBoundedVec2(sp->tilescale, kMaxSpriteScale) || sp->scale.x <= 0.0f || sp->scale.y <= 0.0f) {
            continue;
        }
        Texture* tex = sp->tex;
        if (!ensureTextureUploaded(tex)) {
            // This sprite is queued behind other dirty textures for a later
            // 2048-pixel upload window; never draw undefined GPU memory.
            continue;
        }

        const int srcX0 = std::clamp(static_cast<int>(std::floor(sp->offset.x)), 0, tex->w);
        const int srcY0 = std::clamp(static_cast<int>(std::floor(sp->offset.y)), 0, tex->h);
        const int srcW = std::min(std::max(1, sp->base_w), tex->w - srcX0);
        const int srcH = std::min(std::max(1, sp->base_h), tex->h - srcY0);
        if (srcW <= 0 || srcH <= 0) continue;

        SDL_SetTextureAlphaMod(tex->gpu, static_cast<Uint8>(std::clamp<int>(
                                               static_cast<int>(std::lround(sp->opacity * 255.0f)), 0, 255)));

        if (sp->scaletype == 2) {
            // Professional tiling semantics supplied with the project:
            // tilescale controls each repeated tile's scale, while scale controls
            // the total sprite area.  A fractional final row/column is cropped
            // rather than stretched, so tiled edges remain pixel-correct.
            const float tileScaleX = std::max(sp->tilescale.x, 1.0e-4f);
            const float tileScaleY = std::max(sp->tilescale.y, 1.0e-4f);
            const float tilesX = sp->scale.x / tileScaleX;
            const float tilesY = sp->scale.y / tileScaleY;
            if (tilesX <= 0.0f || tilesY <= 0.0f) continue;

            const float tileWLogical = static_cast<float>(srcW) * tileScaleX;
            const float tileHLogical = static_cast<float>(srcH) * tileScaleY;
            const int totalCols = std::max(1, static_cast<int>(std::ceil(tilesX - 1.0e-6f)));
            const int totalRows = std::max(1, static_cast<int>(std::ceil(tilesY - 1.0e-6f)));

            // Only visit tiles that can touch the 100x82 logical screen.  This
            // preserves the reference math without allowing huge off-screen
            // scales to turn into millions of draw calls.
            int firstCol = 0;
            int firstRow = 0;
            int lastCol = totalCols - 1;
            int lastRow = totalRows - 1;
            if (tileWLogical > 0.0f) {
                firstCol = std::max(0, static_cast<int>(std::floor((-sp->position.x) / tileWLogical)));
                lastCol = std::min(lastCol, static_cast<int>(std::floor(
                                                    (static_cast<float>(rt.fb_width) - sp->position.x - 1.0e-4f) /
                                                    tileWLogical)));
            }
            if (tileHLogical > 0.0f) {
                firstRow = std::max(0, static_cast<int>(std::floor((-sp->position.y) / tileHLogical)));
                lastRow = std::min(lastRow, static_cast<int>(std::floor(
                                                    (static_cast<float>(rt.fb_height) - sp->position.y - 1.0e-4f) /
                                                    tileHLogical)));
            }
            if (firstCol > lastCol || firstRow > lastRow) continue;

            const float tileW = tileWLogical * presentationScale;
            const float tileH = tileHLogical * presentationScale;
            const float dstX = screenRect.x + sp->position.x * presentationScale;
            const float dstY = screenRect.y + std::floor(sp->position.y * presentationScale);

            for (int row = firstRow; row <= lastRow; ++row) {
                const float visibleFracY = std::min(1.0f, tilesY - static_cast<float>(row));
                if (visibleFracY <= 0.0f) continue;
                for (int col = firstCol; col <= lastCol; ++col) {
                    const float visibleFracX = std::min(1.0f, tilesX - static_cast<float>(col));
                    if (visibleFracX <= 0.0f) continue;

                    const SDL_FRect src{static_cast<float>(srcX0), static_cast<float>(srcY0),
                                        static_cast<float>(srcW) * visibleFracX,
                                        static_cast<float>(srcH) * visibleFracY};
                    const SDL_FRect dst{dstX + static_cast<float>(col) * tileW,
                                        dstY + static_cast<float>(row) * tileH,
                                        tileW * visibleFracX, tileH * visibleFracY};
                    SDL_RenderTexture(rt.renderer, tex->gpu, &src, &dst);
                }
            }
        } else {
            const SDL_FRect src{static_cast<float>(srcX0), static_cast<float>(srcY0),
                                static_cast<float>(srcW), static_cast<float>(srcH)};
            const SDL_FRect dst{screenRect.x + sp->position.x * presentationScale,
                                screenRect.y + std::floor(sp->position.y * presentationScale),
                                static_cast<float>(sp->base_w) * sp->scale.x * presentationScale,
                                static_cast<float>(sp->base_h) * sp->scale.y * presentationScale};
            SDL_RenderTexture(rt.renderer, tex->gpu, &src, &dst);
        }
    }

    SDL_SetRenderClipRect(rt.renderer, nullptr);
    SDL_RenderPresent(rt.renderer);
}
