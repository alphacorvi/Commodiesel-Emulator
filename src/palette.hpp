#pragma once

#include <array>
#include <cstdint>

// Exact 256-colour Commodiesel master palette.
// 0x00 is transparent; 0x01..0xFF are opaque.
extern const std::array<std::uint32_t, 256> kPaletteARGB;

inline std::uint32_t PaletteIndexToARGB(std::uint8_t idx) {
    return kPaletteARGB[idx];
}

// Exact Euclidean nearest-colour search over opaque palette entries 0x01..0xFF.
// A small k-d tree keeps framebuffer quantization fast without sacrificing
// nearest-colour correctness.
std::uint8_t ClosestPaletteIndex(std::uint8_t r, std::uint8_t g, std::uint8_t b);
