// coop/dev/window_drill_signature.h -- [dev] the window drill's way of reading and comparing a window: a SIGNATURE, the mean of each colour
// channel over every kBlock x kBlock block of the render target, and the block-wise difference of two of them. No session, no state of the
// drill's: the pixels in, numbers out. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::dev::window_drill {

constexpr int kBlock = 32;   // the signature's block, in pixels

// A window as the drill compares it: one marker per block (the four channels packed, B in the low byte).
struct Sig {
    int w = 0, h = 0, cols = 0, rows = 0;
    std::vector<uint32_t> blk;
    uint32_t Dims() const { return (static_cast<uint32_t>(cols) << 16) | static_cast<uint32_t>(rows); }
};

// The bay window's render target read once and folded to its blocks' channel means; false when it did not read.
bool ReadSig(Sig& out);

// The window's pixels folded to 32 bits (FNV-1a over the render target's bytes); false when they did not read.
bool HashWindow(uint32_t& out);

// The largest difference of any channel between two packed blocks.
int BlockDiff(uint32_t a, uint32_t b);

// What the host's final window and a client's end signature differ by, block by block. `start` and `base` are the two windows the start
// difference is taken between (null for the join arm, whose start difference is 0 in every block).
struct Compared {
    size_t overCount = 0;                 // blocks whose difference grew past the margin
    int worstGrowth = -255, worstAt = 0;  // the largest growth, and its block's index
    int startMax = 0, endMax = 0;         // the largest start and end difference of any block
    char worst[200] = {};                 // the three worst blocks, as " (col,row) +growth [start->end]"
};
Compared Compare(const Sig& hostFinal, const std::vector<uint32_t>* start, const std::vector<uint32_t>* base,
                 const std::vector<uint32_t>& end, int margin);

}  // namespace coop::dev::window_drill
