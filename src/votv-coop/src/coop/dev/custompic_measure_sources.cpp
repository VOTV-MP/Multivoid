// coop/dev/custompic_measure_sources.cpp -- the custom-picture measure drill's M1 loop: photo-sized sources, each captured at
// every size, and what the sizes say about the wire.
//
// A picture the player brings is a photograph, and a flat icon encodes small whatever its size, so the sources are cooked
// textures that are photographic (a satellite image of the Earth, the moon, scanned ground and rock surfaces) and at least 1024
// px on the long side. The gamemode's first poster comes first when the player's Assets folder filled the list. Each candidate
// is loaded by its /Game path, must be a Texture2D whose size accessor reports a long side of 1024 or more, and is pinned; the
// first four that pass are the sources and every one that does not says why. A source is captured at 512, 768, 1024, 1536 and
// 2048 px on the long side, and at its own size when that is larger than 2048 (up to 8192), each twice on fresh targets (the second
// CRC reads the determinism). The largest of the five that fits 1,900,000 bytes is the step-down answer (`fitS`). A last
// capture at 512 after the loop, against the first, reads whether the texture's mips were still streaming in: the frames the
// sources are given before the first capture are counted and said. A source that read stable then runs the raw leg
// (custompic_measure_raw.cpp) at 1024 and 2048 px; one that did not says so. One capture per drill tick.

#include "custompic_measure_detail.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/reflection.h"

#include <algorithm>
#include <cstdio>

namespace coop::dev::custompic_measure::detail {
namespace {

namespace R = ue_wrap::reflection;

constexpr int kMaxSources = 4;
constexpr int32_t kMinLongSide = 1024;      // a source is at least this on its long side
constexpr int32_t kMaxNative = 8192;        // a source's own size is captured when above 2048, up to this
constexpr int32_t kBase[] = {512, 768, 1024, 1536, 2048};
constexpr int kBaseCount = static_cast<int>(sizeof(kBase) / sizeof(kBase[0]));
constexpr size_t kFitBytes = 1900000;       // the wire budget a picture is stepped down to
constexpr int kStreamTicks = 60;            // drill ticks the loaded sources are given before the first capture
constexpr int kRawBase[] = {2, 4};          // the raw leg's sizes, as indexes into kBase: 1024 and 2048
constexpr int kRawCount = static_cast<int>(sizeof(kRawBase) / sizeof(kRawBase[0]));

struct Candidate {
    const wchar_t* path;
    const char* why;   // what the picture is
};
constexpr Candidate kCandidates[] = {
    {L"/Game/meshes/spaceObjects/textures/planet_earth.planet_earth", "a satellite image of the Earth"},
    {L"/Game/textures/misc/tex_moon.tex_moon", "the moon, photographic"},
    {L"/Game/textures/landscape/tex_forestFloor.tex_forestFloor", "a scanned forest floor"},
    {L"/Game/textures/landscape/tex_cliffRock.tex_cliffRock", "a scanned cliff rock"},
    {L"/Game/textures/landscape/tex_grassSpring.tex_grassSpring", "a scanned spring grass"},
    {L"/Game/textures/unsorted/tex_snow.tex_snow", "a scanned snow"},
    {L"/Game/meshes/spaceObjects/textures/planet_jupiter.planet_jupiter", "a photographic Jupiter"},
};

struct Src {
    void* tex = nullptr;
    int32_t w = 0, h = 0;
    ue_wrap::GcPin pin;   // a cooked asset nothing else references
};

enum class Ph : uint8_t { Load, Stream, CapA, CapB, Next, Recheck, Raw, Done };

Ph g_ph = Ph::Load;
Src g_src[kMaxSources];
int g_n = 0;                    // sources accepted
int g_cur = 0;                  // the source being captured
int g_k = 0;                    // the size index within the source
int g_wait = 0;
std::vector<int32_t> g_sizes;   // the current source's long sides
Capture g_a;                    // the size's first capture, held until its second runs
size_t g_bytes[kBaseCount] = {};
bool g_have512 = false;
uint32_t g_crc512 = 0;
bool g_stable = false;          // the current source read stable at the end of its sizes
int g_rawK = 0;                 // the raw leg's size index within kRawBase

std::string Narrow(const wchar_t* w) {
    std::string out;
    for (; *w; ++w) out += static_cast<char>(*w);
    return out;
}

// The first non-null entry of the gamemode's `posters`, or null.
void* GamemodePoster() {
    void* const gm = R::FindObjectByClass(L"mainGamemode_C");
    if (!gm || !R::IsLive(gm)) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(gm), L"posters");
    if (off < 0) return nullptr;
    const auto* view = reinterpret_cast<const ue_wrap::field_io::TArrayView*>(static_cast<const uint8_t*>(gm) + off);
    if (view->num <= 0 || !view->data) return nullptr;
    void* const first = reinterpret_cast<void* const*>(view->data)[0];
    return first && R::IsLive(first) ? first : nullptr;
}

// One candidate judged: false with `why` set when it is not a Texture2D of the sizes a source must be.
bool Judge(void* tex, int32_t& w, int32_t& h, std::string& how, std::string& why) {
    if (!tex || !R::IsLive(tex)) {
        why = "did not load";
        return false;
    }
    if (R::ClassNameOf(tex) != L"Texture2D") {
        why = "is not a Texture2D";
        return false;
    }
    if (!TextureSize(tex, w, h, how)) {
        why = "no size accessor resolved on it";
        return false;
    }
    if (std::max(w, h) < kMinLongSide) {
        char buf[80];
        std::snprintf(buf, sizeof(buf), "%dx%d is under %d px on the long side", w, h, kMinLongSide);
        why = buf;
        return false;
    }
    return true;
}

void Accept(void* tex, int32_t w, int32_t h, const std::string& label, const std::string& how) {
    Src& s = g_src[g_n];
    s.tex = tex;
    s.w = w;
    s.h = h;
    s.pin.Pin(tex);
    char key[40];
    std::snprintf(key, sizeof(key), "cp.src%d.path", g_n);
    Fact(key, "%s", label.c_str());
    std::snprintf(key, sizeof(key), "cp.src%d.dims", g_n);
    Fact(key, "%dx%d (by %s)", w, h, how.c_str());
    ++g_n;
}

void LoadSources() {
    int skipped = 0;
    auto reject = [&](const std::string& label, const std::string& why) {
        char key[40];
        std::snprintf(key, sizeof(key), "cp.srcskip%d", skipped++);
        Fact(key, "%s: %s", label.c_str(), why.c_str());
    };
    int32_t w = 0, h = 0;
    std::string how, why;
    if (void* const poster = GamemodePoster()) {
        if (Judge(poster, w, h, how, why)) Accept(poster, w, h, "gamemode posters[0] (the player's own file)", how);
        else reject("gamemode posters[0]", why);
    }
    for (const Candidate& c : kCandidates) {
        if (g_n >= kMaxSources) break;
        void* const tex = ue_wrap::asset_load::LoadObjectByPath(c.path);
        const std::string label = Narrow(c.path) + " (" + c.why + ")";
        if (Judge(tex, w, h, how, why)) Accept(tex, w, h, label, how);
        else reject(label, why);
    }
}

// The long sides one source is captured at: the five of the step-down rule, and its own size when that is above 2048.
void SizesOf(const Src& s) {
    g_sizes.assign(kBase, kBase + kBaseCount);
    const int32_t native = std::max(s.w, s.h);
    if (native > kBase[kBaseCount - 1] && native <= kMaxNative) g_sizes.push_back(native);
    else if (native > kMaxNative) Note("src%d: its own size %d is over %d, so it is not captured", g_cur, native, kMaxNative);
}

void SayFit() {
    char key[40];
    std::snprintf(key, sizeof(key), "cp.src%d.fitS", g_cur);
    for (int k = kBaseCount - 1; k >= 0; --k) {
        if (g_bytes[k] != 0 && g_bytes[k] <= kFitBytes) {
            Fact(key, "%d (%zu B of %zu)", kBase[k], g_bytes[k], kFitBytes);
            return;
        }
    }
    Fact(key, "none (the 512 px capture is %zu B against %zu)", g_bytes[0], kFitBytes);
}

void BeginSource(int i) {
    g_cur = i;
    g_k = 0;
    g_have512 = false;
    std::fill(g_bytes, g_bytes + kBaseCount, size_t{0});
    SizesOf(g_src[i]);
}

// The next source's sizes, or the end: 0 while it runs, 1 when every source is said.
int NextSource() {
    if (g_cur + 1 < g_n) {
        BeginSource(g_cur + 1);
        g_ph = Ph::CapA;
        return 0;
    }
    g_ph = Ph::Done;
    return 1;
}

}  // namespace

int StepCapture(void* world, Capture& s1024) {
    switch (g_ph) {
    case Ph::Load:
        LoadSources();
        if (g_n == 0) {
            Skipped("cp.M1", "no candidate texture loaded as a Texture2D of 1024 px or more on the long side");
            s1024 = Capture{};
            s1024.why = "no source texture";
            g_ph = Ph::Done;
            return 1;
        }
        Note("%d source(s) loaded; each is given %d drill ticks before the first capture", g_n, kStreamTicks);
        g_wait = 0;
        g_ph = Ph::Stream;
        return 0;
    case Ph::Stream:
        if (++g_wait > kStreamTicks) {
            BeginSource(0);
            g_ph = Ph::CapA;
        }
        return 0;
    case Ph::CapA: {
        const Src& s = g_src[g_cur];
        int32_t w = 0, h = 0;
        TargetSize(s.w, s.h, g_sizes[g_k], w, h);
        TakeCapture(world, s.tex, w, h, g_a);
        if (g_cur == 0 && g_sizes[g_k] == 1024) s1024 = g_a;
        g_ph = Ph::CapB;
        return 0;
    }
    case Ph::CapB: {
        const Src& s = g_src[g_cur];
        Capture b;
        if (g_a.ok) {
            int32_t w = 0, h = 0;
            TargetSize(s.w, s.h, g_sizes[g_k], w, h);
            TakeCapture(world, s.tex, w, h, b);
        }
        ReportSize(g_cur, g_sizes[g_k], g_a, b);
        if (g_k < kBaseCount && g_a.ok) g_bytes[g_k] = g_a.png.size();
        if (g_sizes[g_k] == 512 && g_a.ok) {
            g_have512 = true;
            g_crc512 = g_a.crc;
        }
        g_ph = Ph::Next;
        return 0;
    }
    case Ph::Next:
        g_ph = ++g_k >= static_cast<int>(g_sizes.size()) ? Ph::Recheck : Ph::CapA;
        return 0;
    case Ph::Recheck: {
        const Src& s = g_src[g_cur];
        char key[40];
        std::snprintf(key, sizeof(key), "cp.src%d.stream", g_cur);
        Capture again;
        int32_t w = 0, h = 0;
        TargetSize(s.w, s.h, 512, w, h);
        g_stable = false;
        if (!g_have512) Skipped(key, "the first 512 px capture did not run");
        else if (!TakeCapture(world, s.tex, w, h, again)) Skipped(key, again.why);
        else if (again.crc == g_crc512) {
            g_stable = true;
            Fact(key, "stable (the 512 px capture's CRC %08x at the start and the end of the source)", g_crc512);
        } else {
            Fact(key, "changed (the 512 px capture's CRC %08x then %08x: the mips were still moving)", g_crc512, again.crc);
        }
        SayFit();
        g_rawK = 0;
        if (g_stable) {
            g_ph = Ph::Raw;
            return 0;
        }
        std::snprintf(key, sizeof(key), "cp.src%d.raw", g_cur);
        Skipped(key, "the stream check did not read stable, so the source's pixels are not settled");
        return NextSource();
    }
    case Ph::Raw: {
        const Src& s = g_src[g_cur];
        const int k = kRawBase[g_rawK];
        RawLeg(world, g_cur, s.tex, s.w, s.h, kBase[k], g_bytes[k]);
        if (++g_rawK >= kRawCount) return NextSource();
        return 0;
    }
    case Ph::Done:
        return 1;
    }
    return 1;
}

}  // namespace coop::dev::custompic_measure::detail
