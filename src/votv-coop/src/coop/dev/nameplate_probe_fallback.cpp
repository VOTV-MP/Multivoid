// coop/dev/nameplate_probe_fallback.cpp -- the nameplate probe's fallback arm (see coop/dev/nameplate_probe.h): can a UFont
// built at run time, from the game's own faces plus Windows font files named by path, draw the scripts that font_ui and
// Roboto draw as boxes? The glyph rows again, in three columns: font_ui, that font, Roboto.

#include "nameplate_probe_detail.h"

#include "harness/screenshot.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_screen.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/fstring_utils.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/safe_read.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace coop::dev::nameplate_probe::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace SR = ue_wrap::save_record;

// The reflected layout the font is written to, from the engine's header dump (UFont, FCompositeFont, FCompositeSubFont,
// FTypeface, FTypefaceEntry, FFontData, FInt32Range, UFontFace). CheckLayout reads each of these back from reflection
// and the arm refuses to write on a mismatch.
namespace lay {
constexpr int kFontSize = 0x1D0, kFontCacheType = 0x30, kFontComposite = 0x148, kFontScaling = 0x138;
constexpr int kCompDefault = 0x00, kCompFallback = 0x10, kCompSubs = 0x28, kCompSize = 0x38;
constexpr int kFallbackScale = 0x10;      // FCompositeFallbackFont::ScalingFactor (its Typeface is at 0)
constexpr int kSubTypeface = 0x00, kSubScale = 0x10, kSubRanges = 0x18, kSubCultures = 0x28, kSubSize = 0x38;
constexpr int kEntryName = 0x00, kEntryFont = 0x08, kEntrySize = 0x28;
constexpr int kDataFile = 0x00, kDataHinting = 0x10, kDataPolicy = 0x11, kDataSubFace = 0x14, kDataAsset = 0x18, kDataSize = 0x20;
constexpr int kRangeSize = 0x10, kRangeLowType = 0x00, kRangeLowValue = 0x04, kRangeHighType = 0x08, kRangeHighValue = 0x0C;
constexpr int kFaceSize = 0x58, kFaceSource = 0x30, kFaceHinting = 0x40, kFacePolicy = 0x41, kFaceLayout = 0x42;
constexpr uint8_t kCacheRuntime = 1;      // EFontCacheType::Runtime: GetCompositeFont answers only for this
constexpr uint8_t kPolicyStream = 1;      // EFontLoadingPolicy::Stream (0 LazyLoad, 2 Inline)
constexpr uint8_t kBoundInclusive = 1;    // ERangeBoundTypes::Inclusive
}  // namespace lay

// One script group's face: the Windows font file (the first candidate that exists, under the Fonts folder) and the blocks of
// the script: each Unicode block is one character range of the sub-typeface, whole (the font decides which of its
// codepoints it draws; the ImGui repertoire is no input to this mechanism).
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

constexpr int kSamplePx = 20, kLabelPx = 14;
constexpr float kLabelW = 110.f, kSampleW = 190.f;
constexpr int kPanelZ = 1000;
constexpr float kPanelX = 20.f, kPanelY = 20.f;
constexpr int kLayoutBound = 400;
constexpr int kSettleTicks = 24;   // the faces open and rasterise at the first paint
constexpr int kMenuSettleTicks = 120;   // frames the main menu stands before the panel is built
constexpr int kMaxRanges = 512;

enum class Phase { Wait, Layout, Settle, Done };
Phase g_phase = Phase::Wait;
int g_waited = 0;
void* g_menu = nullptr;   // the menu widget being waited on (compared, never dereferenced)
int g_menuTicks = 0;      // frames it has stood with our button on it
bool g_rebuilt = false;   // the panel was rebuilt once after being destroyed
bool g_faceAsset = false;
ue_wrap::CachedObjRef g_root;
void* g_cell[kRows][3] = {};   // font_ui, the run-time font, Roboto
// The font stays rooted for the process: Slate's font cache keys a composite font by its pointer, and a probe frees nothing it
// could not take back.
ue_wrap::GcPin g_fontPin;
int g_built = 0;
bool g_rowChanged[kRows] = {};

template <class T>
void Put(uint8_t* base, int off, T v) {
    std::memcpy(base + off, &v, sizeof(T));
}

// ---- the layout check ----------------------------------------------------------------------------------------------------------

// Every offset and size the writer relies on, asked of reflection. A struct that does not resolve is said and skipped; a value
// that differs from the dump's refuses the arm.
bool CheckLayout() {
    void* const font = R::FindClass(L"Font");
    void* const face = R::FindClass(L"FontFace");
    if (!font || !face) {
        Fact("fallback layout: a class did not resolve (Font=%p FontFace=%p)", font, face);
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
        if (!st) { Fact("fallback layout: %s size unread", what); return; }
        const int got = R::StructSize(st);
        Fact("fallback layout: %s size 0x%X (dump 0x%X)", what, got, want);
        if (got != want) ++bad;
    };
    auto off = [&](const char* what, void* st, const wchar_t* prop, int want) {
        if (!st) { Fact("fallback layout: %s.%ls offset unread", what, prop); return; }
        const int got = R::FindPropertyOffset(st, prop);
        Fact("fallback layout: %s.%ls offset 0x%X (dump 0x%X)", what, prop, got, want);
        if (got != want) ++bad;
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
    size("UFontFace", face, lay::kFaceSize);
    off("UFontFace", face, L"SourceFilename", lay::kFaceSource);
    off("UFontFace", face, L"Hinting", lay::kFaceHinting);
    off("UFontFace", face, L"LoadingPolicy", lay::kFacePolicy);
    off("UFontFace", face, L"LayoutMethod", lay::kFaceLayout);
    return bad == 0;
}

// ---- reading what the game's font holds ----------------------------------------------------------------------------------------

std::wstring ReadFString(const uint8_t* header) {
    struct { const wchar_t* data; int32_t num; int32_t max; } h{};
    if (!ue_wrap::SafeReadBytes(header, &h, sizeof(h)) || !h.data || h.num <= 1 || h.num > 4096) return {};
    std::wstring s(static_cast<size_t>(h.num - 1), L'\0');
    if (!ue_wrap::SafeReadBytes(h.data, s.data(), s.size() * sizeof(wchar_t))) return {};
    return s;
}

// The typeface array at `src` (a TArray<FTypefaceEntry> header), copied into `out` entry by entry: the bytes, then each
// file name re-minted so the copy owns its own string. Count in `n`; false when the header does not read.
bool CopyEntries(const uint8_t* src, std::vector<uint8_t>& out, int& n) {
    struct { const uint8_t* data; int32_t num; int32_t max; } h{};
    n = 0;
    if (!ue_wrap::SafeReadBytes(src, &h, sizeof(h)) || h.num < 0 || h.num > 64) return false;
    out.assign(static_cast<size_t>(h.num) * lay::kEntrySize, 0);
    for (int i = 0; i < h.num; ++i) {
        uint8_t* const e = out.data() + static_cast<size_t>(i) * lay::kEntrySize;
        if (!ue_wrap::SafeReadBytes(h.data + static_cast<size_t>(i) * lay::kEntrySize, e, lay::kEntrySize)) return false;
        const std::wstring file = ReadFString(e + lay::kEntryFont + lay::kDataFile);
        std::memset(e + lay::kEntryFont + lay::kDataFile, 0, 16);
        if (!file.empty() && !ue_wrap::fstring_utils::MintFString(file, e + lay::kEntryFont + lay::kDataFile)) return false;
    }
    n = h.num;
    return true;
}

// A copy of the typeface whose array header is at `src`, into the (zeroed) header at `dst`.
bool CopyTypeface(const uint8_t* src, uint8_t* dst, const char* what) {
    std::vector<uint8_t> entries;
    int n = 0;
    if (!CopyEntries(src, entries, n)) return false;
    for (int i = 0; i < n; ++i) {
        const uint8_t* const e = entries.data() + static_cast<size_t>(i) * lay::kEntrySize;
        const std::wstring name = SR::ReadFNameAt(e, lay::kEntryName);
        const std::wstring file = ReadFString(e + lay::kEntryFont + lay::kDataFile);
        void* asset = nullptr;
        std::memcpy(&asset, e + lay::kEntryFont + lay::kDataAsset, sizeof(asset));
        Fact("fallback copy %s entry %d: name=%ls file='%ls' asset=%p policy=%u", what, i, name.c_str(), file.c_str(), asset,
             static_cast<unsigned>(e[lay::kEntryFont + lay::kDataPolicy]));
    }
    return SR::ReplaceArray(dst, 0, entries.empty() ? nullptr : entries.data(), n, lay::kEntrySize);
}

// ---- building the font ----------------------------------------------------------------------------------------------------------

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

// The group's blocks as inclusive runs (pairs: low, high); `total` counts their codepoints, `list` names them for the log.
std::vector<int32_t> RangesOf(const Group& g, uint32_t& total, std::string& list) {
    std::vector<int32_t> runs;
    total = 0;
    for (int b = 0; b < g.blockCount; ++b) {
        runs.push_back(static_cast<int32_t>(g.blocks[b].lo));
        runs.push_back(static_cast<int32_t>(g.blocks[b].hi));
        total += g.blocks[b].hi - g.blocks[b].lo + 1;
        char one[40];
        std::snprintf(one, sizeof(one), "%sU+%04X..%04X", b ? " " : "", g.blocks[b].lo, g.blocks[b].hi);
        list += one;
    }
    return runs;
}

// The typeface entry of one file: a name, then FFontData with the file by path, Stream, the face index and, for the
// fallbackface variant, a UFontFace that carries the same file.
bool AppendEntry(std::vector<uint8_t>& out, const std::wstring& path, int subFace, void* faceAsset) {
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
    Put<void*>(d, lay::kDataAsset, faceAsset);
    return true;
}

// A UFontFace at run time: SourceFilename the path, Stream.
void* MakeFontFace(const std::wstring& path, void* outer) {
    void* const face = NS::Spawn(L"FontFace", outer);
    if (!face) return nullptr;
    auto* const f = static_cast<uint8_t*>(face);
    if (!ue_wrap::fstring_utils::MintFString(path, f + lay::kFaceSource)) return nullptr;
    f[lay::kFaceHinting] = 0;
    f[lay::kFacePolicy] = lay::kPolicyStream;
    f[lay::kFaceLayout] = 0;
    return face;
}

// One FCompositeSubFont appended to `subs`, for `g` at `path`.
bool AppendSub(std::vector<uint8_t>& subs, const Group& g, const std::wstring& path, const std::vector<int32_t>& runs,
               void* outer) {
    void* faceAsset = nullptr;
    if (g_faceAsset && !(faceAsset = MakeFontFace(path, outer))) return false;
    std::vector<uint8_t> entry;
    if (!AppendEntry(entry, path, g.subFace, faceAsset)) return false;
    std::vector<uint8_t> rangeBytes(runs.size() / 2 * lay::kRangeSize, 0);
    for (size_t i = 0; i + 1 < runs.size(); i += 2) {
        uint8_t* const r = rangeBytes.data() + i / 2 * lay::kRangeSize;
        r[lay::kRangeLowType] = lay::kBoundInclusive;
        Put<int32_t>(r, lay::kRangeLowValue, runs[i]);
        r[lay::kRangeHighType] = lay::kBoundInclusive;
        Put<int32_t>(r, lay::kRangeHighValue, runs[i + 1]);
    }
    const size_t at = subs.size();
    subs.resize(at + lay::kSubSize, 0);
    uint8_t* const s = subs.data() + at;
    Put<float>(s, lay::kSubScale, 1.0f);
    return SR::ReplaceArray(s, lay::kSubTypeface, entry.data(), 1, lay::kEntrySize) &&
           SR::ReplaceArray(s, lay::kSubRanges, rangeBytes.data(), static_cast<int32_t>(runs.size() / 2), lay::kRangeSize);
}

// The copy of one of font_ui's sub-typefaces, at `src` (an FCompositeSubFont), appended to `subs`.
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
    if (!CopyTypeface(src + lay::kSubTypeface, s + lay::kSubTypeface, "sub-typeface")) return false;
    if (!rangeBytes.empty() &&
        !SR::ReplaceArray(s, lay::kSubRanges, rangeBytes.data(), ranges.num, lay::kRangeSize))
        return false;
    return cultures.empty() || ue_wrap::fstring_utils::MintFString(cultures, s + lay::kSubCultures);
}

// The run-time UFont, or null with the step that failed said. `fontUi` is the game's font.
void* BuildFont(void* fontUi, void* outer, std::string& why) {
    void* const font = NS::Spawn(L"Font", outer);
    if (!font) { why = "SpawnObject returned no UFont"; return nullptr; }
    auto* const f = static_cast<uint8_t*>(font);
    const auto* const src = static_cast<const uint8_t*>(fontUi);
    uint8_t srcCache = 0;
    float srcScale = 0.f, newScale = 0.f;
    ue_wrap::SafeReadBytes(src + lay::kFontCacheType, &srcCache, 1);
    ue_wrap::SafeReadBytes(src + lay::kFontScaling, &srcScale, sizeof(srcScale));
    std::memcpy(&newScale, f + lay::kFontScaling, sizeof(newScale));
    uint8_t newCache = 0;
    std::memcpy(&newCache, f + lay::kFontCacheType, 1);
    Fact("fallback font: new UFont %p; FontCacheType new=%u font_ui=%u, ScalingFactor new=%.2f font_ui=%.2f", font,
         static_cast<unsigned>(newCache), static_cast<unsigned>(srcCache), static_cast<double>(newScale),
         static_cast<double>(srcScale));

    // The game's faces first: default typeface, fallback typeface (and its scale), and any sub-typefaces font_ui carries.
    const uint8_t* const srcComp = src + lay::kFontComposite;
    uint8_t* const comp = f + lay::kFontComposite;
    if (!CopyTypeface(srcComp + lay::kCompDefault, comp + lay::kCompDefault, "default")) {
        why = "the default typeface of font_ui did not copy";
        return nullptr;
    }
    if (!CopyTypeface(srcComp + lay::kCompFallback, comp + lay::kCompFallback, "fallback")) {
        why = "the fallback typeface of font_ui did not copy";
        return nullptr;
    }
    float fallbackScale = 1.f;
    ue_wrap::SafeReadBytes(srcComp + lay::kCompFallback + lay::kFallbackScale, &fallbackScale, sizeof(fallbackScale));
    Put<float>(comp, lay::kCompFallback + lay::kFallbackScale, fallbackScale);

    std::vector<uint8_t> subs;
    int copied = 0;
    {
        struct { const uint8_t* data; int32_t num; int32_t max; } h{};
        if (ue_wrap::SafeReadBytes(srcComp + lay::kCompSubs, &h, sizeof(h)) && h.num > 0 && h.num <= 64) {
            for (int i = 0; i < h.num; ++i) {
                if (!AppendSubCopy(subs, h.data + static_cast<size_t>(i) * lay::kSubSize)) {
                    why = "a sub-typeface of font_ui did not copy";
                    return nullptr;
                }
                ++copied;
            }
        }
    }
    Fact("fallback font: font_ui carries %d sub-typefaces, copied; fallback scale %.2f", copied,
         static_cast<double>(fallbackScale));

    // Then one sub-typeface per script group whose file exists.
    const std::wstring dir = FontsDir();
    g_built = 0;
    for (int gi = 0; gi < kGroupCount; ++gi) {
        const Group& g = kGroups[gi];
        std::wstring picked;
        for (const wchar_t* const* c = g.files; *c; ++c) {
            const std::wstring path = dir + *c;
            const bool exists = !dir.empty() && FileExists(path);
            Fact("fallback face %s: candidate %ls exists=%d", g.name, path.c_str(), exists ? 1 : 0);
            if (exists) { picked = path; break; }
        }
        if (picked.empty()) {
            Fact("fallback face %s: no candidate exists, the group is left to font_ui", g.name);
            continue;
        }
        uint32_t total = 0;
        std::string blockList;
        const std::vector<int32_t> runs = RangesOf(g, total, blockList);
        Fact("fallback face %s: path=%ls subface=%d blocks=%zu codepoints=%u [%s]", g.name, picked.c_str(), g.subFace,
             runs.size() / 2, total, blockList.c_str());
        if (!AppendSub(subs, g, picked, runs, outer)) {
            why = std::string("the sub-typeface for ") + g.name + " did not build";
            return nullptr;
        }
        ++g_built;
    }
    if (g_built == 0) { why = "no face file was found under the Fonts folder"; return nullptr; }

    const int total = copied + g_built;
    if (!SR::ReplaceArray(comp, lay::kCompSubs, subs.data(), total, lay::kSubSize)) {
        why = "the sub-typeface array did not write";
        return nullptr;
    }
    f[lay::kFontCacheType] = lay::kCacheRuntime;
    g_fontPin.Pin(font);
    Fact("fallback font: %d sub-typefaces written (%d copied from font_ui, %d ours), FontCacheType=Runtime, rooted; no font cache "
         "flush made (the font is a new object)", total, copied, g_built);
    return font;
}

// ---- the panel ---------------------------------------------------------------------------------------------------------------

// A row of four cells: a label, then three samples, drawn in font_ui, the run-time font and Roboto. `texts` is what each
// sample says (the script's nick, or the column's name on the header row, which is drawn in font_ui throughout).
bool AddRow(void* vbox, void* tree, const wchar_t* label, const wchar_t* const (&texts)[3], void* fontUi, void* runtime,
            void* roboto, void** outCells) {
    void* const row = NS::Spawn(L"HorizontalBox", tree);
    if (!row) return false;
    if (!AddCell(row, tree, kLabelW, kLabelPx, label, fontUi)) return false;
    void* const a = AddCell(row, tree, kSampleW, kSamplePx, texts[0], fontUi);
    void* const b = AddCell(row, tree, kSampleW, kSamplePx, texts[1], runtime);
    void* const c = AddCell(row, tree, kSampleW, kSamplePx, texts[2], roboto);
    if (!a || !b || !c || !U::AddChild(vbox, row)) return false;
    if (outCells) { outCells[0] = a; outCells[1] = b; outCells[2] = c; }
    return true;
}

bool BuildPanel(void* outer, void* fontUi, void* runtime, void* roboto) {
    void* const root = NS::Spawn(P::name::UserWidgetClass, outer);
    void* const tree = root ? NS::Spawn(P::name::WidgetTreeClass, root) : nullptr;
    void* const border = tree ? NS::Spawn(L"Border", tree) : nullptr;
    void* const vbox = tree ? NS::Spawn(P::name::VerticalBoxClass, tree) : nullptr;
    if (!root || !tree || !border || !vbox) return false;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(root) + P::off::UUserWidget_WidgetTree) = tree;
    *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(tree) + P::off::UWidgetTree_RootWidget) = border;
    if (!U::SetContent(border, vbox)) return false;
    static const wchar_t* const kHeader[3] = {L"font_ui", L"run-time", L"Roboto"};
    if (!AddRow(vbox, tree, L"script", kHeader, fontUi, fontUi, fontUi, nullptr)) return false;
    for (int i = 0; i < kRows; ++i) {
        wchar_t name[32] = {};
        for (int c = 0; c < 31 && kScripts[i].name[c]; ++c) name[c] = static_cast<wchar_t>(kScripts[i].name[c]);
        const wchar_t* const texts[3] = {kScripts[i].text, kScripts[i].text, kScripts[i].text};
        if (!AddRow(vbox, tree, name, texts, fontUi, runtime, roboto, g_cell[i])) return false;
    }
    E::SetWidgetVisibility(root, 3);   // HitTestInvisible: the panel never takes a click
    if (!E::AddWidgetToViewport(root, kPanelZ)) return false;
    PlaceOnViewport(root, kPanelX, kPanelY);
    g_root.Set(root);
    return true;
}

bool Drawn() {
    for (int i = 0; i < kRows; ++i)
        for (int f = 0; f < 3; ++f) {
            ue_wrap::FVector2D sz{};
            if (!U::WidgetDesiredSize(g_cell[i][f], sz) || sz.X <= 0.f || sz.Y <= 0.f) return false;
        }
    return true;
}

void Remove() {
    if (void* const root = g_root.Get()) E::RemoveWidgetFromViewport(root);
    g_root.Reset();
}

void Say() {
    static const char* const kColumn[3] = {"font_ui", "runtime", "Roboto"};
    int unread = 0, changed = 0;
    for (int i = 0; i < kRows; ++i) {
        const Script& s = kScripts[i];
        float w[3] = {};
        for (int f = 0; f < 3; ++f) {
            ue_wrap::FVector2D sz{};
            if (!U::WidgetDesiredSize(g_cell[i][f], sz)) { sz = {}; ++unread; }
            w[f] = sz.X;
            Fact("fallback row %d script=%s font=%s units=%zu first=U+%04X drawn=%.0fx%.0f", i, s.name, kColumn[f],
                 std::wcslen(s.text), static_cast<unsigned>(s.text[0]), static_cast<double>(sz.X), static_cast<double>(sz.Y));
        }
        g_rowChanged[i] = w[1] != w[0];
        if (g_rowChanged[i]) ++changed;
    }
    const wchar_t* const shotName = g_faceAsset ? L"nameplate_probe_fallbackface.png" : L"nameplate_probe_fallback.png";
    const bool shot = harness::screenshot::CaptureNamed(shotName);
    UE_LOGW("rig: SHOT-READY nameplate_probe fallback -> coop-screenshots/%ls saved=%d", shotName, shot ? 1 : 0);
    Remove();
    g_phase = Phase::Done;
    if (!shot) {
        Invalid("the screenshot of the fallback panel was not saved");
        return;
    }
    Pass("fallback: built %d sub-typefaces of ours (faces by %s), %d of %d rows draw at another width than in font_ui (%d sizes "
         "unread), shot saved",
         g_built, g_faceAsset ? "FontFilename and a UFontFace" : "FontFilename", changed, kRows, unread);
}

}  // namespace

void FallbackTick(bool faceAsset) {
    if (g_phase == Phase::Done) return;
    if (g_phase != Phase::Wait && !g_root.Get()) {
        if (g_rebuilt) {
            g_phase = Phase::Done;
            Invalid("the fallback panel was destroyed again before the shot (the menu was left)");
            return;
        }
        g_rebuilt = true;
        Fact("fallback: the panel was destroyed after the menu was ready; waiting for the menu again and rebuilding it once");
        g_menu = nullptr;
        g_menuTicks = 0;
        g_phase = Phase::Wait;
        return;
    }
    switch (g_phase) {
        case Phase::Wait: {
            // The main menu proper: the game's menu widget with our MULTIPLAYER button on it (what the browser drills wait
            // for), the same widget for kMenuSettleTicks frames. The start screen before it moves on to this menu, and the
            // world the panel hangs off goes with it.
            void* const menu = ue_wrap::ui_menu::GamemodeMenu();
            if (!menu || !coop::multiplayer_menu::IsInjectedInto(menu)) {
                g_menu = nullptr;
                g_menuTicks = 0;
                return;
            }
            if (menu != g_menu) {
                g_menu = menu;
                g_menuTicks = 0;
            }
            if (++g_menuTicks < kMenuSettleTicks) return;
            void* const fontUi = R::FindObject(P::name::MenuFontName, P::name::FontClassName);
            void* const roboto = R::FindObject(P::name::FontName, P::name::FontClassName);
            void* const outer = E::GetWorldContext();
            if (!fontUi || !roboto || !outer) {
                g_phase = Phase::Done;
                Invalid("a name did not resolve (font_ui=%p Roboto=%p outer=%p)", fontUi, roboto, outer);
                return;
            }
            g_faceAsset = faceAsset;
            Fact("fallback: font_ui=%p Roboto=%p, faces by %s", fontUi, roboto, faceAsset ? "FontFilename and a UFontFace" : "FontFilename");
            if (!CheckLayout()) {
                g_phase = Phase::Done;
                Invalid("the reflected layout of the font types is not the dump's (see the 'fallback layout' lines)");
                return;
            }
            std::string why;
            void* const runtime = BuildFont(fontUi, outer, why);
            if (!runtime) {
                g_phase = Phase::Done;
                Invalid("the run-time font did not build: %s", why.c_str());
                return;
            }
            if (!BuildPanel(outer, fontUi, runtime, roboto)) {
                Remove();
                g_phase = Phase::Done;
                Invalid("the fallback panel did not build or attach");
                return;
            }
            g_waited = 0;
            g_phase = Phase::Layout;
            return;
        }
        case Phase::Layout:
            if (Drawn()) { g_waited = 0; g_phase = Phase::Settle; return; }
            if (++g_waited >= kLayoutBound) {
                Remove();
                g_phase = Phase::Done;
                Invalid("the fallback panel never reported a drawn size");
            }
            return;
        case Phase::Settle:
            if (++g_waited >= kSettleTicks) Say();
            return;
        case Phase::Done:
            return;
    }
}

}  // namespace coop::dev::nameplate_probe::detail
