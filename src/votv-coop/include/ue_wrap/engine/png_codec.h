// ue_wrap/engine/png_codec.h -- PNG bytes to BGRA pixels and back, by Windows' own imaging codec (WIC); no third-party image
// library. The one place the mod's code decodes or encodes a PNG held in memory: the scene capture reads its render target back
// as PNG bytes (LowEntry's readback) and a baked picture is stored as a PNG file. Pixels are 8-bit BGRA, row-major, no padding.
// No gameplay or network logic. Any thread that may call COM (each call brings COM up and down for itself); the callers are on
// the game thread.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ue_wrap::png_codec {

// Decodes a PNG (or any image WIC knows) held in `data` into BGRA. False, `outBgra` untouched, when the bytes do not decode or
// the image is empty or larger than kMaxSide a side.
inline constexpr int kMaxSide = 4096;
bool DecodeBgra(const uint8_t* data, size_t size, int& outWidth, int& outHeight, std::vector<uint8_t>& outBgra);

// Encodes `width` x `height` BGRA pixels (`bgra` holds width * height * 4 bytes) as a PNG. False, `outPng` untouched, on a bad
// size or a codec failure.
bool EncodePng(const uint8_t* bgra, int width, int height, std::vector<uint8_t>& outPng);

}  // namespace ue_wrap::png_codec
