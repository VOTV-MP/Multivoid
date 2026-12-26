// coop/skin_convert/skin_atlas.cpp -- see skin_atlas.h. Shelves: the textures from the tallest down fill rows left to
// right, each with a border of two pixels that repeats its edge. Of the widths 128..1024 the one with the smallest area
// wins, its height a power of two up to 1024; when none takes them all, every side is made 0.95 of itself and the
// packing tried again.

#include "skin_atlas.h"

#include "skin_resample.h"
#include "skin_texture.h"

#include "miniz.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numeric>

namespace coop::skin_convert {

namespace {

constexpr uint32_t kBorder = 2;
constexpr uint32_t kWidths[] = {128, 256, 512, 1024};
constexpr uint32_t kHeightMin = 16, kHeightMax = 1024;
constexpr double kShrink = 0.95;

struct Size {
    uint32_t width = 0, height = 0;
};

struct Packing {
    uint32_t width = 0, height = 0;
    std::vector<Slot> slots;   // as `sizes`
};

// The shelves at one width. False when a picture is wider than it or the rows pass the height.
bool Shelve(const std::vector<Size>& sizes, const std::vector<size_t>& order, uint32_t width, Packing& out) {
    out.width = width;
    out.slots.assign(sizes.size(), {});
    uint32_t x = 0, y = 0, row = 0;
    for (const size_t i : order) {
        const uint32_t w = sizes[i].width + 2 * kBorder, h = sizes[i].height + 2 * kBorder;
        if (w > width) return false;
        if (x + w > width) {
            x = 0;
            y += row;
            row = 0;
        }
        out.slots[i] = {x + kBorder, y + kBorder, sizes[i].width, sizes[i].height};
        x += w;
        row = std::max(row, h);
    }
    const uint32_t used = y + row;
    out.height = kHeightMin;
    while (out.height < used && out.height <= kHeightMax) out.height *= 2;
    return out.height <= kHeightMax;
}

Packing Pack(const std::vector<Size>& natural, double& factor) {
    std::vector<Size> sizes(natural.size());
    std::vector<size_t> order(natural.size());
    for (factor = 1.0;; factor *= kShrink) {
        for (size_t i = 0; i < natural.size(); ++i) {
            const auto scaled = [&](uint32_t side) {
                return static_cast<uint32_t>(std::max(1.0, std::nearbyint(side * factor)));
            };
            sizes[i] = {scaled(natural[i].width), scaled(natural[i].height)};
        }
        std::iota(order.begin(), order.end(), size_t{0});
        std::stable_sort(order.begin(), order.end(),
                         [&](size_t a, size_t b) { return sizes[a].height > sizes[b].height; });
        Packing best;
        for (const uint32_t width : kWidths) {
            Packing tried;
            if (!Shelve(sizes, order, width, tried)) continue;
            const uint64_t area = static_cast<uint64_t>(tried.width) * tried.height;
            const uint64_t bestArea = static_cast<uint64_t>(best.width) * best.height;
            if (!best.width || area < bestArea ||
                (area == bestArea && std::max(tried.width, tried.height) < std::max(best.width, best.height)))
                best = std::move(tried);
        }
        if (best.width) return best;
    }
}

// The picture at its slot with the border round it.
void Paste(const std::vector<uint8_t>& rgb, const Slot& at, uint32_t canvasWidth, std::vector<uint8_t>& canvas) {
    const int border = static_cast<int>(kBorder), w = static_cast<int>(at.width), h = static_cast<int>(at.height);
    for (int y = -border; y < h + border; ++y) {
        for (int x = -border; x < w + border; ++x) {
            const size_t from = (static_cast<size_t>(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1)) * 3;
            const size_t to = (static_cast<size_t>(static_cast<int>(at.y) + y) * canvasWidth +
                               static_cast<size_t>(static_cast<int>(at.x) + x)) * 4;
            for (int k = 0; k < 3; ++k) canvas[to + k] = rgb[from + k];
        }
    }
}

}  // namespace

Refusal BuildAtlas(const Model& model, const std::atomic<bool>* cancel, Atlas& out) {
    std::vector<bool> used(model.textures.size(), false);
    for (const Face& face : model.faces) used[face[0].texture] = true;
    std::vector<size_t> textures;
    std::vector<Size> sizes;
    for (size_t i = 0; i < model.textures.size(); ++i) {
        if (!used[i]) continue;
        textures.push_back(i);
        sizes.push_back({model.textures[i].width, model.textures[i].height});
    }
    const Packing packing = Pack(sizes, out.factor);
    out.width = packing.width;
    out.height = packing.height;
    out.slots.assign(model.textures.size(), {});

    std::vector<uint8_t> canvas(static_cast<size_t>(out.width) * out.height * 4, 0);
    for (size_t i = 3; i < canvas.size(); i += 4) canvas[i] = 255;
    Pixels picture;
    std::vector<uint8_t> smaller;
    for (size_t n = 0; n < textures.size(); ++n) {
        if (cancel && cancel->load(std::memory_order_relaxed)) return Refusal::Cancelled;
        const Slot& slot = packing.slots[n];
        out.slots[textures[n]] = slot;
        DecodeTexture(model, textures[n], picture);
        if (!FillHoles(picture, cancel)) return Refusal::Cancelled;
        const std::vector<uint8_t>* pixels = &picture.rgb;
        if (slot.width != picture.width || slot.height != picture.height) {
            if (!Resample(picture.rgb, picture.width, picture.height, slot.width, slot.height, cancel, smaller))
                return Refusal::Cancelled;
            pixels = &smaller;
        }
        Paste(*pixels, slot, out.width, canvas);
    }

    size_t length = 0;
    void* const png = tdefl_write_image_to_png_file_in_memory(canvas.data(), static_cast<int>(out.width),
                                                              static_cast<int>(out.height), 4, &length);
    if (!png) return Refusal::NoMemory;
    // Freed on a throwing copy too.
    const std::unique_ptr<void, decltype(&mz_free)> held(png, &mz_free);
    out.png.assign(static_cast<const uint8_t*>(png), static_cast<const uint8_t*>(png) + length);
    return Refusal::None;
}

}  // namespace coop::skin_convert
