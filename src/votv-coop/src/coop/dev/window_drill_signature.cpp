// coop/dev/window_drill_signature.cpp -- see coop/dev/window_drill_signature.h.

#include "coop/dev/window_drill_signature.h"

#include "coop/interactables/window_draw_stream.h"

#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/devices/window_canvas.h"

#include <algorithm>
#include <cstdio>

namespace coop::dev::window_drill {

namespace WS = coop::window_draw_stream;
namespace WC = ue_wrap::window_canvas;
namespace WB = ue_wrap::whiteboard_draw;

bool HashWindow(uint32_t& out) {
    void* const win = WS::Window();
    void* const rt = win ? WC::RenderTarget(win) : nullptr;
    if (!rt) return false;
    WB::FlushRenderThread();
    std::vector<uint8_t> px;
    int32_t w = 0, h = 0;
    if (!WB::ReadTargetPixels(rt, px, w, h) || px.empty()) return false;
    uint64_t hash = 0xcbf29ce484222325ull;
    for (uint8_t b : px) hash = (hash ^ b) * 0x100000001b3ull;
    out = static_cast<uint32_t>(hash ^ (hash >> 32));
    return true;
}

bool ReadSig(Sig& out) {
    void* const win = WS::Window();
    void* const rt = win ? WC::RenderTarget(win) : nullptr;
    if (!rt) return false;
    WB::FlushRenderThread();
    std::vector<uint8_t> px;
    int32_t w = 0, h = 0;
    if (!WB::ReadTargetPixels(rt, px, w, h) || w <= 0 || h <= 0 || px.size() != static_cast<size_t>(w) * static_cast<size_t>(h) * 4) return false;
    out.w = w;
    out.h = h;
    out.cols = (w + kBlock - 1) / kBlock;
    out.rows = (h + kBlock - 1) / kBlock;
    const size_t blocks = static_cast<size_t>(out.cols) * static_cast<size_t>(out.rows);
    std::vector<uint32_t> sum(blocks * 4, 0), count(blocks, 0);
    for (int y = 0; y < h; ++y) {
        const size_t row = static_cast<size_t>(y / kBlock) * static_cast<size_t>(out.cols);
        const uint8_t* p = px.data() + static_cast<size_t>(y) * static_cast<size_t>(w) * 4;
        for (int x = 0; x < w; ++x, p += 4) {
            const size_t b = row + static_cast<size_t>(x / kBlock);
            for (int c = 0; c < 4; ++c) sum[b * 4 + static_cast<size_t>(c)] += p[c];
            ++count[b];
        }
    }
    out.blk.assign(blocks, 0);
    for (size_t b = 0; b < blocks; ++b) {
        uint32_t packed = 0;
        for (int c = 0; c < 4; ++c)
            packed |= ((sum[b * 4 + static_cast<size_t>(c)] + count[b] / 2) / count[b]) << (8 * c);
        out.blk[b] = packed;
    }
    return true;
}

int BlockDiff(uint32_t a, uint32_t b) {
    int worst = 0;
    for (int c = 0; c < 4; ++c) {
        const int d = static_cast<int>((a >> (8 * c)) & 0xFF) - static_cast<int>((b >> (8 * c)) & 0xFF);
        worst = (std::max)(worst, d < 0 ? -d : d);
    }
    return worst;
}

Compared Compare(const Sig& hostFinal, const std::vector<uint32_t>* start, const std::vector<uint32_t>* base,
                 const std::vector<uint32_t>& end, int margin) {
    struct Over {
        int growth, at, from, to;
    };
    Compared out;
    std::vector<Over> over;
    const size_t blocks = hostFinal.blk.size();
    for (size_t b = 0; b < blocks; ++b) {
        const int from = start ? BlockDiff((*start)[b], (*base)[b]) : 0;
        const int to = BlockDiff(hostFinal.blk[b], end[b]);
        out.startMax = (std::max)(out.startMax, from);
        out.endMax = (std::max)(out.endMax, to);
        if (to - from > out.worstGrowth) {
            out.worstGrowth = to - from;
            out.worstAt = static_cast<int>(b);
        }
        if (to - from > margin) over.push_back({to - from, static_cast<int>(b), from, to});
    }
    out.overCount = over.size();
    std::sort(over.begin(), over.end(), [](const Over& a, const Over& b) { return a.growth > b.growth; });
    int used = 0;
    for (size_t i = 0; i < over.size() && i < 3 && used < static_cast<int>(sizeof(out.worst)) - 60; ++i)
        used += std::snprintf(out.worst + used, sizeof(out.worst) - static_cast<size_t>(used), " (%d,%d) +%d [%d->%d]", over[i].at % hostFinal.cols,
                              over[i].at / hostFinal.cols, over[i].growth, over[i].from, over[i].to);
    return out;
}

}  // namespace coop::dev::window_drill
