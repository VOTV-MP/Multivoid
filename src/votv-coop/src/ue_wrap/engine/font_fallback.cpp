// ue_wrap/engine/font_fallback.cpp -- see ue_wrap/engine/font_fallback.h.

#include "ue_wrap/engine/font_fallback.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/fstring_utils.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/safe_read.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ue_wrap::font_fallback {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace SR = ue_wrap::save_record;

// The reflected layout the font is written to, from the engine's header dump (UFont, FCompositeFont, FCompositeSubFont,
// FTypeface, FTypefaceEntry, FFontData, FInt32Range). LayoutHolds reads each back from reflection and the build is
// refused on a mismatch.
namespace lay {
constexpr int kFontSize = 0x1D0, kFontCacheType = 0x30, kFontComposite = 0x148, kFontScaling = 0x138;
constexpr int kCompDefault = 0x00, kCompFallback = 0x10, kCompSubs = 0x28, kCompSize = 0x38;
constexpr int kFallbackScale = 0x10;      // FCompositeFallbackFont::ScalingFactor (its Typeface is at 0)
constexpr int kSubTypeface = 0x00, kSubScale = 0x10, kSubRanges = 0x18, kSubCultures = 0x28, kSubSize = 0x38;
constexpr int kEntryName = 0x00, kEntryFont = 0x08, kEntrySize = 0x28;
constexpr int kDataFile = 0x00, kDataHinting = 0x10, kDataPolicy = 0x11, kDataSubFace = 0x14, kDataAsset = 0x18, kDataSize = 0x20;
constexpr int kRangeSize = 0x10, kRangeLowType = 0x00, kRangeLowValue = 0x04, kRangeHighType = 0x08, kRangeHighValue = 0x0C;
constexpr uint8_t kCacheRuntime = 1;      // EFontCacheType::Runtime: GetCompositeFont answers only for this
constexpr uint8_t kPolicyStream = 1;      // EFontLoadingPolicy::Stream (0 LazyLoad, 2 Inline)
constexpr uint8_t kBoundInclusive = 1;    // ERangeBoundTypes::Inclusive
}  // namespace lay

// One script group's face: the Windows font file (the first candidate that exists, under the Fonts folder) and the blocks of
// the script: each Unicode block is one character range of the sub-typeface, whole (the font decides which of its
// codepoints it draws).
struct Block {
    uint32_t lo, hi;
};
struct Group {
    const char* name;
    const wchar_t* files[3];   // candidates, null-ended
    int subFace;               // the face inside a collection file
    Block blocks[6];
    int blockCount;
};
constexpr Group kGroups[] = {
    // Greek and Coptic, Greek Extended.
    {"Greek", {L"segoeui.ttf", nullptr}, 0, {{0x0370, 0x03FF}, {0x1F00, 0x1FFF}}, 2},
    // Arabic, Arabic Supplement, Arabic Extended-A, Presentation Forms-A and -B.
    {"Arabic", {L"segoeui.ttf", nullptr}, 0,
     {{0x0600, 0x06FF}, {0x0750, 0x077F}, {0x08A0, 0x08FF}, {0xFB50, 0xFDFF}, {0xFE70, 0xFEFF}}, 5},
    // Hebrew, and its letters among the Alphabetic Presentation Forms.
    {"Hebrew", {L"segoeui.ttf", nullptr}, 0, {{0x0590, 0x05FF}, {0xFB1D, 0xFB4F}}, 2},
    // segoeui.ttf carries no Thai (its cmap, read offline); Tahoma does.
    {"Thai", {L"tahoma.ttf", nullptr}, 0, {{0x0E00, 0x0E7F}}, 1},
    // Devanagari, Devanagari Extended.
    {"Devanagari", {L"Nirmala.ttf", L"Nirmala.ttc", nullptr}, 0, {{0x0900, 0x097F}, {0xA8E0, 0xA8FF}}, 2},
    // Miscellaneous Symbols, Dingbats, and the pictograph blocks from Mahjong through Symbols and Pictographs Extended-A.
    {"Emoji", {L"seguiemj.ttf", nullptr}, 0, {{0x2600, 0x27BF}, {0x1F000, 0x1FAFF}}, 2},
};
constexpr int kGroupCount = static_cast<int>(sizeof(kGroups) / sizeof(kGroups[0]));
constexpr int kMaxRanges = 512;

template <class T>
void Put(uint8_t* base, int off, T v) {
    std::memcpy(base + off, &v, sizeof(T));
}

// ---- the layout check ----------------------------------------------------------------------------------------------------------

// Every offset and size the writer relies on, asked of reflection; a mismatch is said. A struct that does not resolve is
// said and counts as a mismatch. Said once, the answer latched.
bool LayoutHolds() {
    static int answer = -1;
    if (answer >= 0) return answer == 1;
    void* const font = R::FindClass(L"Font");
    if (!font) {
        UE_LOGE("[font_fallback] the UFont class did not resolve: no fallback font is built");
        answer = 0;
        return false;
    }
    void* const comp = R::PropertyInnerStruct(font, L"CompositeFont");
    void* const deft = comp ? R::PropertyInnerStruct(comp, L"DefaultTypeface") : nullptr;
    void* const sub = comp ? R::PropertyArrayInnerStruct(comp, L"SubTypefaces") : nullptr;
    void* const entry = deft ? R::PropertyArrayInnerStruct(deft, L"Fonts") : nullptr;
    void* const data = entry ? R::PropertyInnerStruct(entry, L"Font") : nullptr;
    void* const range = sub ? R::PropertyArrayInnerStruct(sub, L"CharacterRanges") : nullptr;
    int bad = 0;
    auto size = [&](const char* what, void* st, int want) {
        const int got = st ? R::StructSize(st) : -1;
        if (got != want) {
            UE_LOGE("[font_fallback] layout: %s size 0x%X (dump 0x%X)", what, got, want);
            ++bad;
        }
    };
    auto off = [&](const char* what, void* st, const wchar_t* prop, int want) {
        const int got = st ? R::FindPropertyOffset(st, prop) : -1;
        if (got != want) {
            UE_LOGE("[font_fallback] layout: %s.%ls offset 0x%X (dump 0x%X)", what, prop, got, want);
            ++bad;
        }
    };
    size("UFont", font, lay::kFontSize);
    off("UFont", font, L"FontCacheType", lay::kFontCacheType);
    off("UFont", font, L"ScalingFactor", lay::kFontScaling);
    off("UFont", font, L"CompositeFont", lay::kFontComposite);
    size("FCompositeFont", comp, lay::kCompSize);
    off("FCompositeFont", comp, L"DefaultTypeface", lay::kCompDefault);
    off("FCompositeFont", comp, L"FallbackTypeface", lay::kCompFallback);
    off("FCompositeFont", comp, L"SubTypefaces", lay::kCompSubs);
    size("FCompositeSubFont", sub, lay::kSubSize);
    off("FCompositeSubFont", sub, L"Typeface", lay::kSubTypeface);
    off("FCompositeSubFont", sub, L"ScalingFactor", lay::kSubScale);
    off("FCompositeSubFont", sub, L"CharacterRanges", lay::kSubRanges);
    off("FCompositeSubFont", sub, L"Cultures", lay::kSubCultures);
    size("FTypefaceEntry", entry, lay::kEntrySize);
    off("FTypefaceEntry", entry, L"Name", lay::kEntryName);
    off("FTypefaceEntry", entry, L"Font", lay::kEntryFont);
    size("FFontData", data, lay::kDataSize);
    off("FFontData", data, L"FontFilename", lay::kDataFile);
    off("FFontData", data, L"Hinting", lay::kDataHinting);
    off("FFontData", data, L"LoadingPolicy", lay::kDataPolicy);
    off("FFontData", data, L"SubFaceIndex", lay::kDataSubFace);
    off("FFontData", data, L"FontFaceAsset", lay::kDataAsset);
    size("FInt32Range", range, lay::kRangeSize);
    answer = bad == 0 ? 1 : 0;
    if (bad) UE_LOGE("[font_fallback] %d layout values differ from the dump: no fallback font is built", bad);
    return answer == 1;
}

// ---- the face table, resolved once ---------------------------------------------------------------------------------------------

struct Face {
    const Group* group = nullptr;
    std::wstring path;
    std::vector<int32_t> runs;   // inclusive pairs: low, high
};

std::wstring FontsDir() {
    wchar_t win[MAX_PATH] = {};
    const UINT n = ::GetWindowsDirectoryW(win, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return {};
    std::wstring d(win);
    for (wchar_t& c : d) if (c == L'\\') c = L'/';
    return d + L"/Fonts/";
}

bool FileExists(const std::wstring& path) {
    const DWORD a = ::GetFileAttributesW(path.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// The table's faces that exist on this machine, each said once (path, subface, blocks); a script whose files are all
// missing is said once and left to the base font.
const std::vector<Face>& Faces() {
    static std::vector<Face> faces;
    static bool resolved = false;
    if (resolved) return faces;
    resolved = true;
    const std::wstring dir = FontsDir();
    for (const Group& g : kGroups) {
        Face f;
        f.group = &g;
        for (const wchar_t* const* c = g.files; *c; ++c) {
            const std::wstring path = dir + *c;
            if (!dir.empty() && FileExists(path)) { f.path = path; break; }
        }
        if (f.path.empty()) {
            UE_LOGW("[font_fallback] %s: no candidate file exists under the Fonts folder, the script is left to the base font",
                    g.name);
            continue;
        }
        uint32_t total = 0;
        std::string list;
        for (int b = 0; b < g.blockCount; ++b) {
            f.runs.push_back(static_cast<int32_t>(g.blocks[b].lo));
            f.runs.push_back(static_cast<int32_t>(g.blocks[b].hi));
            total += g.blocks[b].hi - g.blocks[b].lo + 1;
            char one[40];
            std::snprintf(one, sizeof(one), "%sU+%04X..%04X", b ? " " : "", g.blocks[b].lo, g.blocks[b].hi);
            list += one;
        }
        UE_LOGW("[font_fallback] %s: path=%ls subface=%d blocks=%d codepoints=%u [%s]", g.name, f.path.c_str(), g.subFace,
                g.blockCount, total, list.c_str());
        faces.push_back(std::move(f));
    }
    return faces;
}

// ---- reading what the base font holds ------------------------------------------------------------------------------------------

std::wstring ReadFString(const uint8_t* header) {
    struct { const wchar_t* data; int32_t num; int32_t max; } h{};
    if (!ue_wrap::SafeReadBytes(header, &h, sizeof(h)) || !h.data || h.num <= 1 || h.num > 4096) return {};
    std::wstring s(static_cast<size_t>(h.num - 1), L'\0');
    if (!ue_wrap::SafeReadBytes(h.data, s.data(), s.size() * sizeof(wchar_t))) return {};
    return s;
}

// The typeface array at `src` (a TArray<FTypefaceEntry> header) copied into the (zeroed) header at `dst`, entry by entry:
// the bytes, then each file name re-minted so the copy owns its own string. Count in `n`; false when it does not copy.
bool CopyTypeface(const uint8_t* src, uint8_t* dst, int& n) {
    struct { const uint8_t* data; int32_t num; int32_t max; } h{};
    n = 0;
    if (!ue_wrap::SafeReadBytes(src, &h, sizeof(h)) || h.num < 0 || h.num > 64) return false;
    std::vector<uint8_t> entries(static_cast<size_t>(h.num) * lay::kEntrySize, 0);
    for (int i = 0; i < h.num; ++i) {
        uint8_t* const e = entries.data() + static_cast<size_t>(i) * lay::kEntrySize;
        if (!ue_wrap::SafeReadBytes(h.data + static_cast<size_t>(i) * lay::kEntrySize, e, lay::kEntrySize)) return false;
        const std::wstring file = ReadFString(e + lay::kEntryFont + lay::kDataFile);
        std::memset(e + lay::kEntryFont + lay::kDataFile, 0, 16);
        if (!file.empty() && !ue_wrap::fstring_utils::MintFString(file, e + lay::kEntryFont + lay::kDataFile)) return false;
    }
    n = h.num;
    return SR::ReplaceArray(dst, 0, entries.empty() ? nullptr : entries.data(), n, lay::kEntrySize);
}

// ---- building the font -----------------------------------------------------------------------------------------------------------

// The typeface entry of one file: a name, then FFontData with the file by path, Stream and the face index.
bool AppendEntry(std::vector<uint8_t>& out, const std::wstring& path, int subFace) {
    const size_t at = out.size();
    out.resize(at + lay::kEntrySize, 0);
    uint8_t* const e = out.data() + at;
    const R::FName name = ue_wrap::fname_utils::StringToFName(L"Regular");
    std::memcpy(e + lay::kEntryName, &name, sizeof(name));
    uint8_t* const d = e + lay::kEntryFont;
    if (!ue_wrap::fstring_utils::MintFString(path, d + lay::kDataFile)) return false;
    d[lay::kDataHinting] = 0;
    d[lay::kDataPolicy] = lay::kPolicyStream;
    Put<int32_t>(d, lay::kDataSubFace, subFace);
    return true;
}

// One FCompositeSubFont appended to `subs`, for the face `f`.
bool AppendSub(std::vector<uint8_t>& subs, const Face& f) {
    std::vector<uint8_t> entry;
    if (!AppendEntry(entry, f.path, f.group->subFace)) return false;
    std::vector<uint8_t> rangeBytes(f.runs.size() / 2 * lay::kRangeSize, 0);
    for (size_t i = 0; i + 1 < f.runs.size(); i += 2) {
        uint8_t* const r = rangeBytes.data() + i / 2 * lay::kRangeSize;
        r[lay::kRangeLowType] = lay::kBoundInclusive;
        Put<int32_t>(r, lay::kRangeLowValue, f.runs[i]);
        r[lay::kRangeHighType] = lay::kBoundInclusive;
        Put<int32_t>(r, lay::kRangeHighValue, f.runs[i + 1]);
    }
    const size_t at = subs.size();
    subs.resize(at + lay::kSubSize, 0);
    uint8_t* const s = subs.data() + at;
    Put<float>(s, lay::kSubScale, 1.0f);
    return SR::ReplaceArray(s, lay::kSubTypeface, entry.data(), 1, lay::kEntrySize) &&
           SR::ReplaceArray(s, lay::kSubRanges, rangeBytes.data(), static_cast<int32_t>(f.runs.size() / 2), lay::kRangeSize);
}

// The copy of one of the base font's sub-typefaces, at `src` (an FCompositeSubFont), appended to `subs`.
bool AppendSubCopy(std::vector<uint8_t>& subs, const uint8_t* src) {
    const size_t at = subs.size();
    subs.resize(at + lay::kSubSize, 0);
    uint8_t* const s = subs.data() + at;
    if (!ue_wrap::SafeReadBytes(src, s, lay::kSubSize)) return false;
    const std::wstring cultures = ReadFString(s + lay::kSubCultures);
    struct { const uint8_t* data; int32_t num; int32_t max; } ranges{};
    std::memcpy(&ranges, s + lay::kSubRanges, sizeof(ranges));
    std::vector<uint8_t> rangeBytes;
    if (ranges.num > 0 && ranges.num <= kMaxRanges * 4) {
        rangeBytes.resize(static_cast<size_t>(ranges.num) * lay::kRangeSize);
        if (!ue_wrap::SafeReadBytes(ranges.data, rangeBytes.data(), rangeBytes.size())) return false;
    }
    // The copy owns its arrays: zero the headers it took from the source before anything is written through them.
    std::memset(s + lay::kSubTypeface, 0, 16);
    std::memset(s + lay::kSubRanges, 0, 16);
    std::memset(s + lay::kSubCultures, 0, 16);
    int n = 0;
    if (!CopyTypeface(src + lay::kSubTypeface, s + lay::kSubTypeface, n)) return false;
    if (!rangeBytes.empty() &&
        !SR::ReplaceArray(s, lay::kSubRanges, rangeBytes.data(), ranges.num, lay::kRangeSize))
        return false;
    return cultures.empty() || ue_wrap::fstring_utils::MintFString(cultures, s + lay::kSubCultures);
}

// The run-time UFont over `base`, not yet rooted, or null with the step that failed in `why`.
void* BuildFont(void* base, void* outer, int& ours, int& copied, std::string& why) {
    void* const cls = R::FindClass(L"Font");
    void* const font = cls ? E::SpawnUObject(cls, outer) : nullptr;
    if (!font) { why = "SpawnObject returned no UFont"; return nullptr; }
    auto* const f = static_cast<uint8_t*>(font);
    const auto* const src = static_cast<const uint8_t*>(base);

    // The base font's faces first: default typeface, fallback typeface (and its scale), and any sub-typefaces it carries.
    const uint8_t* const srcComp = src + lay::kFontComposite;
    uint8_t* const comp = f + lay::kFontComposite;
    int n = 0;
    if (!CopyTypeface(srcComp + lay::kCompDefault, comp + lay::kCompDefault, n)) {
        why = "the default typeface of the base font did not copy";
        return nullptr;
    }
    if (!CopyTypeface(srcComp + lay::kCompFallback, comp + lay::kCompFallback, n)) {
        why = "the fallback typeface of the base font did not copy";
        return nullptr;
    }
    float fallbackScale = 1.f;
    ue_wrap::SafeReadBytes(srcComp + lay::kCompFallback + lay::kFallbackScale, &fallbackScale, sizeof(fallbackScale));
    Put<float>(comp, lay::kCompFallback + lay::kFallbackScale, fallbackScale);

    std::vector<uint8_t> subs;
    copied = 0;
    struct { const uint8_t* data; int32_t num; int32_t max; } h{};
    if (ue_wrap::SafeReadBytes(srcComp + lay::kCompSubs, &h, sizeof(h)) && h.num > 0 && h.num <= 64) {
        for (int i = 0; i < h.num; ++i) {
            if (!AppendSubCopy(subs, h.data + static_cast<size_t>(i) * lay::kSubSize)) {
                why = "a sub-typeface of the base font did not copy";
                return nullptr;
            }
            ++copied;
        }
    }

    // Then one sub-typeface per script whose file exists.
    ours = 0;
    for (const Face& face : Faces()) {
        if (!AppendSub(subs, face)) {
            why = std::string("the sub-typeface for ") + face.group->name + " did not build";
            return nullptr;
        }
        ++ours;
    }
    if (ours == 0) { why = "no face file was found under the Fonts folder"; return nullptr; }
    if (!SR::ReplaceArray(comp, lay::kCompSubs, subs.data(), copied + ours, lay::kSubSize)) {
        why = "the sub-typeface array did not write";
        return nullptr;
    }
    f[lay::kFontCacheType] = lay::kCacheRuntime;
    return font;
}

// ---- the cache -------------------------------------------------------------------------------------------------------------------

// One entry per base font ever asked for, the failures too (a null `font`), so a base that cannot be built is not retried on
// every text write. The fonts stay rooted for the process: Slate's font cache keys a composite font by its pointer. The
// vector is never destroyed, so no pin releases during static destruction at unload.
struct Entry {
    void* basePtr = nullptr;
    ue_wrap::CachedObjRef base;
    void* font = nullptr;
    ue_wrap::GcPin pin;
};

std::vector<Entry>& Cache() {
    static auto* const cache = new std::vector<Entry>();
    return *cache;
}

}  // namespace

void* WithSystemFallback(void* baseFont) {
    if (!baseFont) return nullptr;
    std::vector<Entry>& cache = Cache();
    for (const Entry& e : cache) {
        if (e.font == baseFont) return baseFont;
        if (e.basePtr == baseFont && e.base.Alive()) return e.font;
    }
    if (!LayoutHolds()) return nullptr;
    void* outer = ue_wrap::world_singleton::GameInstance();
    if (!outer) outer = E::GetWorldContext();
    if (!outer) return nullptr;   // not yet: asked again at the next write

    const auto t0 = std::chrono::steady_clock::now();
    int ours = 0, copied = 0;
    std::string why;
    void* const font = BuildFont(baseFont, outer, ours, copied, why);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    Entry e;
    e.basePtr = baseFont;
    e.base.Set(baseFont);
    if (font && e.pin.Pin(font)) {
        e.font = font;
        UE_LOGW("[font_fallback] base %p -> run-time font %p: %d sub-typefaces (%d copied from the base, %d ours), "
                "FontCacheType=Runtime, rooted, built in %.2f ms", baseFont, font, copied + ours, copied, ours, ms);
    } else {
        UE_LOGE("[font_fallback] base %p kept: the run-time font did not build (%s)", baseFont,
                font ? "it could not be rooted" : why.c_str());
    }
    void* const result = e.font;
    cache.push_back(std::move(e));
    return result;
}

bool WrapFontInfo(void* fontInfo) {
    if (!fontInfo) return false;
    void*& fontObject = *static_cast<void**>(fontInfo);   // FSlateFontInfo::FontObject is its first member
    void* const withSystem = WithSystemFallback(fontObject);
    if (!withSystem) return false;
    fontObject = withSystem;
    return true;
}

}  // namespace ue_wrap::font_fallback
