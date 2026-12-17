#pragma once

#include <SDL3/SDL.h>

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "cpu_scheduler.hpp"
#include "cpu_timing.hpp"
#include "terminal.hpp"
#include "lua.h"
#include "lualib.h"

struct Vec2 {
    float x{0};
    float y{0};
};

struct Texture {
    int id{0};
    int w{0};
    int h{0};
    std::vector<std::uint8_t> pixels;  // palette indices
    SDL_Texture* gpu{nullptr};          // lazily uploaded SDL texture
    bool dirty{true};                   // palette data changed
    bool uploaded_once{false};          // show prior pixels while the upload queue is busy
    std::uint64_t last_set_frame{static_cast<std::uint64_t>(-1)};
    std::vector<std::uint8_t> dirty_rows; // budget actual changed rows, not entire texture
    ~Texture() { if (gpu) SDL_DestroyTexture(gpu); }
    // Empty preserves the original Commodiesel convention (palette index 0 is
    // transparent).  When present this separates transparency from colour so
    // artwork can contain opaque black and antialiased edges.
    std::vector<std::uint8_t> alpha;
};

struct Sprite {
    int id{0};
    Texture* tex{nullptr};
    Vec2 position{0, 0};
    Vec2 scale{1, 1};
    Vec2 offset{0, 0};
    Vec2 tilescale{1, 1};
    int base_w{0};
    int base_h{0};
    int scaletype{1};  // 0/1=stretch,2=tile
    int zindex{0};
    float opacity{1.0f};
    bool visible{true};
};

struct RenderState {
    bool text{true};
    bool graphics{true};
    double priority{0};
    std::uint8_t textbg{0x00};
    std::uint8_t graphicsbg{0x00};
    std::uint8_t textcolour{0x00};
    std::size_t vram_used{0};
};

struct AudioChannel {
    double freq{0.0};
    double volume{0.0};
    double duty{0.5};  // pulse duty: 0.125/0.25/0.5/0.75
    bool active{false};
    int ttl_samples{-1};  // auto-stop after N samples; -1 = sustain
    double gain{0.0};     // smoothed gain to reduce clicks/zipper noise
    bool noise_short{false};  // short mode (tap 6) vs long mode (tap 1)
    double filter1{0.0};
    double filter2{0.0};
};

struct AudioState {
    AudioChannel pulse1;
    AudioChannel pulse2;
    AudioChannel triangle;
    AudioChannel noise;
    double phase_p1{0.0};
    double phase_p2{0.0};
    double phase_tri{0.0};
    std::uint16_t lfsr{1};
    double noise_accum{0.0};  // per-channel accum for noise stepping
    // Post-mix filter state (2x high-pass + 1x low-pass)
    double hp1_prev_in{0.0};
    double hp1_prev_out{0.0};
    double hp2_prev_in{0.0};
    double hp2_prev_out{0.0};
    double lp_out{0.0};
    double body_lp{0.0};
    double treble_lp{0.0};
    double noise_tone_lp{0.0};
    double air_lp{0.0};
};

struct ControlCallback {
    int port;
    int ref;  // Lua registry reference
};

struct GPIOCallback {
    int port;
    int ref;
};

struct Task {
    lua_State* thread{nullptr};
    bool cancelled{false};
    int ref{-1};  // registry reference to keep coroutine alive
    CpuSchedule cpu;
};

struct Runtime {
    TerminalModel terminal;
    TerminalDisplay terminalDisplay;
    bool graphics_requested{false};
    bool headless_console{false};
    lua_State* input_waiter{nullptr};
    std::string input_reply;
    bool input_reply_ready{false};
    std::uint8_t shell_textcolour{0}, shell_textbg{1}, shell_graphicsbg{0};
    SDL_Window* window{nullptr};
    SDL_Renderer* renderer{nullptr};
    SDL_Texture* framebuf{nullptr};
    SDL_AudioStream* audio_stream{nullptr};
    int fb_width{100};
    int fb_height{82};
    int window_scale{8};
    std::size_t base_vram_bytes{16 * 1024};
    std::size_t extra_vram_bytes{0};
    bool unlimited_vram{false};
    bool fullspeed_luau{false}; // no logical CPU limit; host preemption still enabled
    bool calibrated_timing{true};
    CpuTiming::Profiles timing_profiles;
    CpuTiming::Profiles* timing_for_compile(){return calibrated_timing?&timing_profiles:nullptr;}
    void select_turbo(int speed){turbo=speed;timing_profiles.setTurbo(speed);}
    int turbo{kTurboDefault}; // selected value
    int effective_turbo() const { return turbo; }
    unsigned interrupt_samples{0};
    std::uint64_t last_host_event_pump_ns{0};
    std::deque<SDL_Event> deferred_keyboard_events; // replay only outside active Lua calls
    std::uint64_t frame_index{0};
    lua_State* active_thread{nullptr};
    CpuSchedule* active_cpu{nullptr}; // valid only during lua_resume
    int upload_pixels_left{0}; // 2048 changed pixels earned each 60Hz tick, batched until display

    std::vector<std::unique_ptr<Texture>> textures;
    std::vector<std::unique_ptr<Sprite>> sprites;
    std::vector<Sprite*> draw_scratch;  // reused each frame; avoids allocator churn
    // Optional full-colour framebuffer supplied directly by Lua as ARGB8888.
    // The legacy sprite path remains palette based for existing programs.
    int next_texture_id{1};
    int next_sprite_id{1};
    RenderState render;

    AudioState audio;
    double sample_rate{44100.0};

    std::vector<ControlCallback> control_callbacks;
    std::vector<GPIOCallback> gpio_callbacks;
    std::vector<double> gpio_voltage;
    std::vector<std::uint8_t> gpio_colour;
    Vec2 control_joy[2]{{0, 0}, {0, 0}};
    bool control_a[2]{false, false};
    bool control_b[2]{false, false};
    bool control_start[2]{false, false};
    bool control_select[2]{false, false};

    bool audio_dump_enabled{false};
    std::string audio_dump_path;
    std::vector<float> audio_dump_samples;
    std::vector<float> audio_scratch; // owned by the audio callback

    // Virtual filesystem root (absolute path)
    std::string fs_root;
    std::string fs_dir{"/"};  // current virtual working directory
    std::unordered_map<std::string, std::string> shell_env; // no host env access

    // Task scheduler
    std::vector<Task> tasks;

    // Lua main state
    lua_State* L{nullptr};
    lua_State* script_thread{nullptr};
    std::string script_name;
    int script_thread_ref{-1};
    CpuSchedule script_cpu;
    bool stop_script_requested{false};
    std::string stop_script_message;

    bool running{true};
};

inline void LockRuntimeAudio(Runtime& rt) {
    if (rt.audio_stream) SDL_LockAudioStream(rt.audio_stream);
}

inline void UnlockRuntimeAudio(Runtime& rt) {
    if (rt.audio_stream) SDL_UnlockAudioStream(rt.audio_stream);
}

// Binding install
void RegisterBindings(Runtime& rt);

// Runtime helpers
void RenderFrame(Runtime& rt);
void PumpEvents(Runtime& rt);
void AudioCallback(void* userdata, SDL_AudioStream* stream, int additional_amount, int total_amount);

// Utility
double NoteToFrequency(const std::string& note);
