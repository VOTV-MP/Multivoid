// coop/dev/content_measure_formats.cpp -- the measure drill's picture-format arm (`content_drill=formats`, the HOST): what the
// game's own encoders write, so the constants a picture lane names are measured and not assumed.
//
// The drill's stroke legs run first (a whiteboard stroked by the game's path, read once settled); this arm then prints, one
// `MEASURE <fact> = <value>` line each: the board's render target as a PNG at quality 1 and 100 through LowEntry's
// TextureRenderTarget2DToBytes (sizes, byte-equality, the chunk list, the header), the same target as a JPEG at quality 90, the
// bay window's getCode bytes by their JPEG segments, and what two initDraw(false) calls on the stroked board do under the
// ProcessEvent firewall (ue_wrap::Call returns false when the firewall absorbed a fault). The chunk and segment walks are
// content_measure_formats_walk.cpp.

#include "content_measure_detail.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::content_measure::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;

constexpr uint8_t kFormatPng = 1;
constexpr uint8_t kFormatJpeg = 2;
constexpr uint64_t kCpfOutParm = 0x100, kCpfReturnParm = 0x400;

std::string Equal(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    char buf[100];
    if (a.size() != b.size()) {
        std::snprintf(buf, sizeof(buf), "no (sizes differ: %zu and %zu)", a.size(), b.size());
        return buf;
    }
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i] != b[i]) {
            std::snprintf(buf, sizeof(buf), "no (same size, first difference at byte %zu)", i);
            return buf;
        }
    return "yes";
}

void PngFacts(Board& a) {
    std::vector<uint8_t> q1, q100;
    WB::FlushRenderThread();
    void* const surface = Surface(a);
    const bool ok1 = WB::EncodeBoard(surface, kFormatPng, 1, q1);
    const bool ok100 = WB::EncodeBoard(surface, kFormatPng, 100, q100);
    if (!ok1 || !ok100) {
        for (const char* f : {"fmt.png.q1.bytes", "fmt.png.q100.bytes", "fmt.png.q_equal", "fmt.png.chunks", "fmt.png.ihdr"})
            Fact(f, "UNMEASURABLE (the LowEntry encoder call did not run)");
        return;
    }
    Fact("fmt.png.q1.bytes", "%zu", q1.size());
    Fact("fmt.png.q100.bytes", "%zu", q100.size());
    Fact("fmt.png.q_equal", "%s", Equal(q1, q100).c_str());
    Fact("fmt.png.chunks", "%s", ClipFact("q1: " + PngChunkList(q1) + " | q100: " + PngChunkList(q100)).c_str());
    const PngHead h = PngHeaderOf(q1);
    if (h.ok) Fact("fmt.png.ihdr", "%ux%u, bit depth %u, colour type %u, interlace %u", h.w, h.h, h.depth, h.colour, h.interlace);
    else Fact("fmt.png.ihdr", "UNMEASURABLE (no IHDR in the q1 output: %s)", EncodingOf(q1));
}

void JpegBoardFacts(Board& a) {
    std::vector<uint8_t> jpg;
    if (!WB::EncodeBoard(Surface(a), kFormatJpeg, 90, jpg)) {
        Fact("fmt.jpeg.q90.bytes", "UNMEASURABLE (the LowEntry encoder call did not run)");
        Fact("fmt.jpeg.q90.segments", "UNMEASURABLE (the LowEntry encoder call did not run)");
        return;
    }
    Fact("fmt.jpeg.q90.bytes", "%zu (%s)", jpg.size(), EncodingOf(jpg));
    Fact("fmt.jpeg.q90.segments", "%s", ClipFact(JpegSegmentList(jpg)).c_str());
}

// ---- the bay window's getCode ------------------------------------------------------------------------------------------

struct Found {
    void* first = nullptr;
    size_t count = 0;
};

void WindowFacts() {
    constexpr int32_t kArr = static_cast<int32_t>(sizeof(ue_wrap::field_io::TArrayView));
    void* const cls = R::FindClass(L"d_window_C");
    Found found;
    if (cls)
        OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t) {
            Found& f = *static_cast<Found*>(ctx);
            if (!f.first) f.first = obj;
            ++f.count;
        }, &found);
    if (!found.first) {
        Fact("fmt.jpeg.window", "none found");
        return;
    }
    void* const fn = R::FindFunction(cls, L"getCode");
    if (!fn) {
        Fact("fmt.jpeg.window", "UNMEASURABLE (d_window_C has no getCode)");
        return;
    }
    // The array comes back in the one output or return parameter whose size is a TArray's.
    int32_t off = -1;
    for (const R::ParamInfo& p : R::FunctionParams(fn))
        if ((p.flags & (kCpfOutParm | kCpfReturnParm)) && p.size == kArr) off = p.offset;
    ue_wrap::ParamFrame f(fn);
    if (off < 0 || !f.valid() || !ue_wrap::Call(found.first, f) || !f.data() || off + kArr > f.FrameSize()) {
        Fact("fmt.jpeg.window", "UNMEASURABLE (getCode did not run or returns no array)");
        return;
    }
    ue_wrap::field_io::TArrayView arr{};
    std::memcpy(&arr, static_cast<uint8_t*>(f.data()) + off, sizeof(arr));
    std::vector<uint8_t> bytes;
    if (arr.data && arr.num > 0) bytes.assign(arr.data, arr.data + arr.num);
    if (arr.data) R::EngineFree(arr.data);
    Note("the window: %zu d_window_C instance(s), the first one read", found.count);
    Fact("fmt.jpeg.window", "%s", ClipFact(JpegSegmentList(bytes)).c_str());
}

// ---- initDraw(false) twice ------------------------------------------------------------------------------------------------

void DoubleEnd(Board& a) {
    void* const surface = Surface(a);
    Note("double end: the board's canvas is %s before the two initDraw(false) calls", CanvasOpen(a) ? "OPEN" : "closed");
    const bool first = WB::InitDraw(surface, false, nullptr);
    Note("double end: the first initDraw(false) %s", first ? "returned" : "was absorbed by the firewall");
    const bool second = WB::InitDraw(surface, false, nullptr);
    Note("double end: the second initDraw(false) %s", second ? "returned" : "was absorbed by the firewall");
    if (first && second) Fact("fmt.double_end", "ok");
    else Fact("fmt.double_end", "the ProcessEvent firewall caught call %d (its text is in the log between the double end notes)", first ? 2 : 1);
}

}  // namespace

bool FormatsMode() {
    static const bool s = coop::config::ResolveEnum(::coop::config_registry::rows::content_drill) == "formats";
    return s;
}

int StepFormats(Board& a, const char*& why) {
    if (!Surface(a)) {
        why = "the stroked board has no surface to read";
        return -1;
    }
    const PixelDiff inked = Compare(a.pre, a.post);
    if (inked.ok) Note("the game stroke inked %lld px of the board before it is encoded", static_cast<long long>(inked.px));
    else Note("the board's two reads could not be compared (%s)", inked.why);
    PngFacts(a);
    JpegBoardFacts(a);
    WindowFacts();
    DoubleEnd(a);
    return 1;
}

}  // namespace coop::dev::content_measure::detail
