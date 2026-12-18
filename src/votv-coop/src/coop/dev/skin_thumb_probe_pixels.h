// coop/dev/skin_thumb_probe_pixels.h -- what a picture the skin thumbnail probe exported holds, read back from its file.
// Private to the probe (skin_thumb_probe.cpp).

#pragma once

#include <string>

namespace coop::dev::skin_thumb_probe::detail {

// The mean of the picture's pixels, each on a 0..255 scale: the luminance (0.299 R + 0.587 G + 0.114 B) and the alpha.
struct PixelStats {
    double meanLuminance = 0.0;
    double meanAlpha = 0.0;
};

// Decodes the image at `path` with the system's own image codec and measures it. False, `out` untouched, when the file does not
// decode. Game thread.
bool ReadPixelStats(const std::wstring& path, PixelStats& out);

}  // namespace coop::dev::skin_thumb_probe::detail
