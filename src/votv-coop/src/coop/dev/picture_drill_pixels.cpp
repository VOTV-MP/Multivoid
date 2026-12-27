// coop/dev/picture_drill_pixels.cpp -- the client's check of a landed picture's pixels: the file its store kept for the picture's
// id, read through the mod's strict PNG decoder, against the host's fixture made again from the picture's name
// (mvdrill_<process id>_<n>.png). Alpha is exact at 0 and 255 and within 3 between; colour within 2 at every alpha, 0 too.
// One line per picture. The store writes on a thread of its own: the check waits until it has no write left and the
// file is kept, and says INVALID when that never comes. A store that keeps nothing has no bytes to judge: no line.
// See coop/dev/picture_drill.h.

#include "picture_drill_detail.h"

#include "coop/content_store/content_store.h"
#include "coop/object_content/formats/png_decode.h"

#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

namespace coop::dev::picture_drill::detail {
namespace {

namespace CPD = coop::custom_picture::dev;
namespace CS  = coop::content_store;
namespace PD  = coop::object_content::formats::png_decode;

constexpr int kAlphaOff = 3;    // between 0 and 255; at 0 and at 255 the alpha is exact
constexpr int kColourOff = 2;

std::vector<CPD::Id> g_right;   // the pictures judged right: each is read and said once
uint64_t g_waitSince = 0;       // when the store's file now waited for was first missed; 0: none is waited for

// True: every texel is the fixture's, within the bounds. False after a verdict.
bool Compare(const CPD::Row& row, int variant, const PD::Image& got) {
    unsigned long pid = 0;
    int n = 0;
    if (swscanf_s(row.name.c_str(), L"mvdrill_%lu_%d.png", &pid, &n) != 2) {
        Invalid("the picture '%ls' has no fixture's name", row.name.c_str());
        return false;
    }
    constexpr int kSide = fixture::kSide;
    if (got.width != kSide || got.height != kSide) {
        Fail("'%ls' (list %u) landed %d x %d, the fixture is %d x %d", row.name.c_str(), static_cast<unsigned>(row.list), got.width,
             got.height, kSide, kSide);
        return false;
    }
    const std::vector<uint8_t> want = fixture::Pixels(static_cast<ue_wrap::main_gamemode_pictures::List>(row.list), n, variant,
                                                      fixture::SaltOf(static_cast<uint32_t>(pid)));
    int alphaMost = 0, colourMost = 0;
    size_t first = want.size();
    for (size_t i = 0; i < want.size(); i += 4) {
        const int alpha = want[i + 3];
        const int alphaOff = std::abs(got.rgba[i + 3] - alpha);
        int colourOff = 0;
        for (size_t c = 0; c < 3; ++c) colourOff = std::max(colourOff, std::abs(got.rgba[i + c] - want[i + c]));
        alphaMost = std::max(alphaMost, alphaOff);
        colourMost = std::max(colourMost, colourOff);
        const bool wrong = alphaOff > (alpha == 0 || alpha == 255 ? 0 : kAlphaOff) || colourOff > kColourOff;
        if (wrong && first == want.size()) first = i;
    }
    Fact("pixels of '%ls' (list %u): largest alpha error %d, largest colour error %d", row.name.c_str(),
         static_cast<unsigned>(row.list), alphaMost, colourMost);
    if (first == want.size()) return true;
    const uint8_t* const w = want.data() + first;
    const uint8_t* const g = got.rgba.data() + first;
    Fail("'%ls' (list %u): wrong texel at x %d, y %d: wanted %u %u %u %u, got %u %u %u %u (R G B A)", row.name.c_str(),
         static_cast<unsigned>(row.list), static_cast<int>(first / 4) % kSide, static_cast<int>(first / 4) / kSide, w[0], w[1], w[2],
         w[3], g[0], g[1], g[2], g[3]);
    return false;
}

}  // namespace

bool PixelsRight(const CPD::Row& row, int variant) {
    if (Ended()) return false;
    if (std::find(g_right.begin(), g_right.end(), row.id) != g_right.end()) return true;
    const CS::Now store = CS::Current();
    if (store.state == CS::State::Off || !store.bound || *store.bound == 0) return true;   // as its own Keep: nothing is kept
    const std::filesystem::path file = store.writes == 0 ? CS::KeptFile(row.id) : std::filesystem::path();
    if (file.empty()) {
        if (g_waitSince == 0) g_waitSince = Now();
        else if (Now() - g_waitSince > kBoundMs) Invalid("the store never kept '%ls' with no write left", row.name.c_str());
        return false;
    }
    g_waitSince = 0;
    std::ifstream in(file, std::ios::binary);
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    PD::Image image;
    const PD::Refusal why = PD::Decode(bytes.data(), bytes.size(), image);
    if (why != PD::Refusal::None) {
        Fail("the kept bytes of '%ls' do not decode: %s", row.name.c_str(), PD::RefusalName(why));
        return false;
    }
    if (!Compare(row, variant, image)) return false;
    g_right.push_back(row.id);
    return true;
}

}  // namespace coop::dev::picture_drill::detail
