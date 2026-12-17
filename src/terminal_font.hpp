#pragma once
#include <array>
#include <cstdint>
// Character patterns recovered from the supplied Commodiesel screenshots.
// Unobserved glyphs are reconstructed; this is not an official font asset.
namespace TerminalFont {
inline constexpr int width=300, height=246, subpixel=128, unit=128;
// Fixed 300x246 text raster. Only the graphics resolution is adjustable.
// Integer text grid and spacing measured from the supplied Godot reference.
inline constexpr int left=2*unit, right=2*unit, top=4*unit, lineStep=10*unit;
inline constexpr int usable=width*subpixel-left-right;
inline constexpr int glyphHeight=5, underlineRow=6, cellHeight=underlineRow+1;
inline constexpr int promptY=(height-cellHeight-1)*unit;
inline constexpr int outputRows=(promptY-top)/lineStep;
inline constexpr bool isUpper(char c) { return c>='A'&&c<='Z'; }
struct Glyph { int width; std::array<std::uint8_t,5> rows; };
inline constexpr Glyph glyph(char c) {
    if(isUpper(c))c=static_cast<char>(c-'A'+'a');
    switch(c) {
    case ' ': return {4, {0, 0, 0, 0, 0}};
    case '!': return {1, {1, 1, 1, 0, 1}};
    case '"': return {3, {5, 5, 0, 0, 0}};
    case '#': return {5, {10, 31, 10, 31, 10}};
    case '$': return {4, {7, 10, 6, 5, 14}};
    case '%': return {5, {25, 26, 4, 11, 19}};
    case '&': return {4, {4, 10, 4, 10, 5}};
    case '\'': return {1, {1, 1, 0, 0, 0}};
    case '(': return {2, {1, 2, 2, 2, 1}};
    case ')': return {2, {2, 1, 1, 1, 2}};
    case '*': return {5, {0, 21, 14, 21, 0}};
    case '+': return {5, {4, 4, 31, 4, 4}};
    case ',': return {1, {0, 0, 0, 0, 1}};
    case '-': return {3, {0, 0, 7, 0, 0}};
    case '.': return {1, {0, 0, 0, 0, 1}};
    case '/': return {3, {1, 1, 2, 4, 4}};
    case '0': return {4, {6, 9, 9, 9, 6}};
    case '1': return {3, {6, 2, 2, 2, 7}};
    case '2': return {4, {14, 1, 6, 8, 15}};
    case '3': return {4, {14, 1, 6, 1, 14}};
    case '4': return {4, {10, 10, 15, 2, 2}};
    case '5': return {4, {15, 8, 14, 1, 14}};
    case '6': return {4, {6, 8, 14, 9, 6}};
    case '7': return {4, {15, 1, 2, 4, 4}};
    case '8': return {4, {6, 9, 6, 9, 6}};
    case '9': return {4, {6, 9, 7, 1, 6}};
    case ':': return {1, {0, 1, 0, 1, 0}};
    case ';': return {1, {0, 1, 0, 1, 1}};
    case '<': return {3, {1, 2, 4, 2, 1}};
    case '=': return {3, {0, 7, 0, 7, 0}};
    case '>': return {3, {4, 2, 1, 2, 4}};
    case '?': return {4, {6, 9, 2, 0, 2}};
    case '@': return {5, {14, 17, 23, 21, 14}};
    case '[': return {2, {3, 2, 2, 2, 3}};
    case '\\': return {3, {4, 4, 2, 1, 1}};
    case ']': return {2, {3, 1, 1, 1, 3}};
    case '^': return {5, {4, 10, 17, 0, 0}};
    case '_': return {4, {0, 0, 0, 0, 15}};
    case '`': return {2, {2, 1, 0, 0, 0}};
    case 'a': return {4, {6, 9, 15, 9, 9}};
    case 'b': return {4, {14, 9, 15, 9, 14}};
    case 'c': return {4, {6, 9, 8, 9, 6}};
    case 'd': return {4, {14, 9, 9, 9, 14}};
    case 'e': return {3, {7, 4, 7, 4, 7}};
    case 'f': return {3, {7, 4, 7, 4, 4}};
    case 'g': return {4, {7, 8, 11, 9, 6}};
    case 'h': return {4, {9, 9, 15, 9, 9}};
    case 'i': return {1, {1, 1, 1, 1, 1}};
    case 'j': return {3, {1, 1, 1, 5, 2}};
    case 'k': return {4, {9, 10, 12, 10, 9}};
    case 'l': return {3, {4, 4, 4, 4, 7}};
    case 'm': return {5, {17, 27, 21, 17, 17}};
    case 'n': return {5, {17, 25, 21, 19, 17}};
    case 'o': return {4, {6, 9, 9, 9, 6}};
    case 'p': return {4, {14, 9, 14, 8, 8}};
    case 'q': return {4, {6, 9, 9, 9, 6}};
    case 'r': return {4, {14, 9, 14, 10, 9}};
    case 's': return {4, {7, 8, 6, 1, 14}};
    case 't': return {3, {7, 2, 2, 2, 2}};
    case 'u': return {4, {9, 9, 9, 9, 6}};
    case 'v': return {5, {17, 17, 10, 10, 4}};
    case 'w': return {5, {17, 21, 21, 21, 10}};
    case 'x': return {5, {17, 10, 4, 10, 17}};
    case 'y': return {5, {17, 10, 4, 4, 4}};
    case 'z': return {4, {15, 1, 6, 8, 15}};
    case '{': return {3, {3, 2, 4, 2, 3}};
    case '|': return {1, {1, 1, 1, 1, 1}};
    case '}': return {3, {6, 2, 1, 2, 6}};
    case '~': return {5, {0, 9, 22, 0, 0}};
    default: return {4,{6,9,2,0,2}};
    }
}
// A four-pixel space and exactly two blank columns after each glyph.
// The same integer advance is used for painting, wrapping and cursor hit testing.
inline constexpr int advance(char c) {
    return (c==' '?4:glyph(c).width+2)*unit;
}
inline constexpr int cursorWidth=4*unit;
} // namespace TerminalFont
