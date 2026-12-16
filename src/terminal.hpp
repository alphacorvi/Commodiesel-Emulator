#pragma once
#include <SDL3/SDL.h>
#include "terminal_model.hpp"
#include <streambuf>
struct Runtime;
struct TerminalDisplay {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* texture = nullptr;
    SDL_Texture* overlay = nullptr;
    std::uint64_t revision = 0, overlayRevision = 0;
    std::uint32_t fg = 0, bg = 0, overlayFg = 0, overlayBg = 0;
    SDL_FRect screen{};
    bool blink = false, overlayBlink = false, redraw = true;
    bool inputDragging = false;
};
class TerminalStream : public std::streambuf {
    TerminalModel& model;
    std::streambuf* mirror;
    std::uint32_t colour;
protected:
    std::streamsize xsputn(const char* s, std::streamsize n) override;
    int_type overflow(int_type c) override;
    int sync() override;
public:
    void writeRich(std::string_view text);
    TerminalStream(TerminalModel& m, std::streambuf* output=nullptr, std::uint32_t c=0):model(m),mirror(output),colour(c){}
};
bool OpenTerminal(Runtime& rt);
void CloseTerminal(Runtime& rt);
void DrawTerminal(Runtime& rt);
void DrawTerminalOverlay(Runtime& rt, const SDL_FRect& screen);
void DropTerminalOverlay(Runtime& rt);
bool HandleTerminalEvent(Runtime& rt, const SDL_Event& event);
void TerminalPrint(Runtime& rt, std::string_view text);
