// ue_wrap/engine/font_letters.cpp -- see ue_wrap/engine/font_letters.h.

#include "ue_wrap/engine/font_letters.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/fstring_utils.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"

#include <windows.h>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace ue_wrap::font_letters {
namespace {

namespace R  = ue_wrap::reflection;
namespace SR = ue_wrap::save_record;
namespace OI = ue_wrap::object_index;
namespace P  = ue_wrap::profile;

#include "ue_wrap/engine/font_letters_table.inc"

constexpr int kRowCount = static_cast<int>(sizeof(kRows) / sizeof(kRows[0]));
constexpr int kRunCount = static_cast<int>(sizeof(kRuns) / sizeof(kRuns[0]));
static_assert(kRows[kRowCount - 1].firstRun + kRows[kRowCount - 1].runCount == kRunCount,
              "font_letters_table.inc: the last row does not end at the last run");

// The reflected layout the font is written to, from the engine's header dump (UFont, FCompositeFont, FCompositeSubFont,
// FTypefaceEntry, FFontData, FInt32Range). LayoutHolds reads each back from reflection and nothing is written on a
// mismatch.
namespace lay {
constexpr int kFontSize = 0x1D0, kFontCacheType = 0x30, kFontComposite = 0x148;
constexpr int kCompSubs = 0x28, kCompSize = 0x38;
constexpr int kSubTypeface = 0x00, kSubScale = 0x10, kSubRanges = 0x18, kSubSize = 0x38;
constexpr int kEntryName = 0x00, kEntryFont = 0x08, kEntrySize = 0x28;
constexpr int kDataFile = 0x00, kDataHinting = 0x10, kDataPolicy = 0x11, kDataSubFace = 0x14, kDataAsset = 0x18, kDataSize = 0x20;
constexpr int kRangeSize = 0x10, kRangeLowType = 0x00, kRangeLowValue = 0x04, kRangeHighType = 0x08, kRangeHighValue = 0x0C;
constexpr uint8_t kCacheRuntime = 1;      // EFontCacheType::Runtime: GetCompositeFont answers only for this
constexpr uint8_t kPolicyStream = 1;      // EFontLoadingPolicy::Stream (0 LazyLoad, 2 Inline)
constexpr uint8_t kBoundInclusive = 1;    // ERangeBoundTypes::Inclusive
}  // namespace lay

// EObjectFlags (UE4.27 ObjectMacros.h): the class default object, and an object whose load has not finished
// (NeedInitialization, NeedLoad, NeedPostLoad, NeedPostLoadSubobjects).
constexpr int32_t kRfClassDefaultObject = 0x10;
constexpr int32_t kRfNotLoaded = 0x200 | 0x400 | 0x1000 | 0x2000;

// A font born or listed and not yet looked at.
struct Pending {
    void* obj;
    int32_t index;
};

void* g_fontClass = nullptr;
bool g_listening = false;
std::vector<Pending> g_pending;
std::vector<const wchar_t*> g_written;   // the table's names of the fonts written

template <class T>
void Put(uint8_t* base, int off, T v) {
    std::memcpy(base + off, &v, sizeof(T));
}

// ---- the layout check ----------------------------------------------------------------------------------------------------------

// Every offset and size the writer relies on, asked of reflection; each mismatch is named, and a struct that does not
// resolve counts as one. The answer is latched.
bool LayoutHolds() {
    static int answer = -1;
    if (answer >= 0) return answer == 1;
    void* const font = g_fontClass;
    void* const comp = R::PropertyInnerStruct(font, L"CompositeFont");
    void* const sub = comp ? R::PropertyArrayInnerStruct(comp, L"SubTypefaces") : nullptr;
    void* const face = sub ? R::PropertyInnerStruct(sub, L"Typeface") : nullptr;
    void* const entry = face ? R::PropertyArrayInnerStruct(face, L"Fonts") : nullptr;
    void* const data = entry ? R::PropertyInnerStruct(entry, L"Font") : nullptr;
    void* const range = sub ? R::PropertyArrayInnerStruct(sub, L"CharacterRanges") : nullptr;
    int bad = 0;
    auto size = [&](const char* what, void* st, int want) {
        const int got = st ? R::StructSize(st) : -1;
        if (got != want) {
            UE_LOGW("[font_letters] layout: %s size 0x%X (dump 0x%X)", what, got, want);
            ++bad;
        }
    };
    auto off = [&](const char* what, void* st, const wchar_t* prop, int want) {
        const int got = st ? R::FindPropertyOffset(st, prop) : -1;
        if (got != want) {
            UE_LOGW("[font_letters] layout: %s.%ls offset 0x%X (dump 0x%X)", what, prop, got, want);
            ++bad;
        }
    };
    size("UFont", font, lay::kFontSize);
    off("UFont", font, L"FontCacheType", lay::kFontCacheType);
    off("UFont", font, L"CompositeFont", lay::kFontComposite);
    size("FCompositeFont", comp, lay::kCompSize);
    off("FCompositeFont", comp, L"SubTypefaces", lay::kCompSubs);
    size("FCompositeSubFont", sub, lay::kSubSize);
    off("FCompositeSubFont", sub, L"Typeface", lay::kSubTypeface);
    off("FCompositeSubFont", sub, L"ScalingFactor", lay::kSubScale);
    off("FCompositeSubFont", sub, L"CharacterRanges", lay::kSubRanges);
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
    if (bad) UE_LOGE("[font_letters] %d layout values differ from the dump: no letters are written into any font", bad);
    return answer == 1;
}

// ---- the face files ------------------------------------------------------------------------------------------------------------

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

// The path of `file` under the Windows Fonts folder, empty when it is not there. Each name is looked up once per process.
std::wstring PathOf(const wchar_t* file) {
    struct Looked {
        const wchar_t* file;
        std::wstring path;
    };
    static std::vector<Looked> looked;
    for (const Looked& l : looked)
        if (std::wcscmp(l.file, file) == 0) return l.path;
    const std::wstring dir = FontsDir();
    std::wstring path = dir + file;
    if (dir.empty() || !FileExists(path)) path.clear();
    looked.push_back({file, path});
    return path;
}

// The first of the row's candidate files that exists, empty when none does.
std::wstring FaceFile(const Row& row) {
    for (const wchar_t* const file : row.files) {
        if (!file) break;
        std::wstring path = PathOf(file);
        if (!path.empty()) return path;
    }
    return {};
}

// ---- building the sub-typefaces ------------------------------------------------------------------------------------------------

// The typeface entry of one file: a name, then FFontData with the file by path, Stream, face 0.
bool AppendEntry(std::vector<uint8_t>& out, const std::wstring& path) {
    const size_t at = out.size();
    out.resize(at + lay::kEntrySize, 0);
    uint8_t* const e = out.data() + at;
    const R::FName name = ue_wrap::fname_utils::StringToFName(L"Regular");
    std::memcpy(e + lay::kEntryName, &name, sizeof(name));
    uint8_t* const d = e + lay::kEntryFont;
    if (!ue_wrap::fstring_utils::MintFString(path, d + lay::kDataFile)) return false;
    d[lay::kDataHinting] = 0;
    d[lay::kDataPolicy] = lay::kPolicyStream;
    Put<int32_t>(d, lay::kDataSubFace, 0);
    return true;
}

// One FCompositeSubFont appended to `subs`: the face at `path` over the row's runs.
bool AppendSub(std::vector<uint8_t>& subs, const Row& row, const std::wstring& path) {
    std::vector<uint8_t> entry;
    if (!AppendEntry(entry, path)) return false;
    std::vector<uint8_t> ranges(static_cast<size_t>(row.runCount) * lay::kRangeSize, 0);
    for (int i = 0; i < row.runCount; ++i) {
        const Run& run = kRuns[row.firstRun + i];
        uint8_t* const r = ranges.data() + static_cast<size_t>(i) * lay::kRangeSize;
        r[lay::kRangeLowType] = lay::kBoundInclusive;
        Put<int32_t>(r, lay::kRangeLowValue, static_cast<int32_t>(run.first));
        r[lay::kRangeHighType] = lay::kBoundInclusive;
        Put<int32_t>(r, lay::kRangeHighValue, static_cast<int32_t>(run.last));
    }
    const size_t at = subs.size();
    subs.resize(at + lay::kSubSize, 0);
    uint8_t* const s = subs.data() + at;
    Put<float>(s, lay::kSubScale, 1.0f);
    return SR::ReplaceArray(s, lay::kSubTypeface, entry.data(), 1, lay::kEntrySize) &&
           SR::ReplaceArray(s, lay::kSubRanges, ranges.data(), row.runCount, lay::kRangeSize);
}

// ---- writing one font ----------------------------------------------------------------------------------------------------------

// The table's own spelling of the font's name, or null for a font the table does not hold.
const wchar_t* TableName(void* font) {
    for (const Row& row : kRows)
        if (R::NameEquals(R::NameOf(font), row.font)) return row.font;
    return nullptr;
}

// Writes the sub-typefaces of the table's rows into the loaded font `obj`, named `name`. True when the font holds them.
bool Write(void* obj, const wchar_t* name) {
    if (!LayoutHolds()) return false;
    auto* const font = static_cast<uint8_t*>(obj);
    if (font[lay::kFontCacheType] != lay::kCacheRuntime) {
        UE_LOGW("[font_letters] %ls is left as it is: its FontCacheType is not Runtime", name);
        return false;
    }
    int32_t held = 0;
    std::memcpy(&held, font + lay::kFontComposite + lay::kCompSubs + P::off::TArray_Num, sizeof(held));
    if (held != 0) {
        UE_LOGW("[font_letters] %ls is left as it is: it holds %d sub-typefaces of its own", name, held);
        return false;
    }
    std::vector<uint8_t> subs;
    int groups = 0, runs = 0;
    for (const Row& row : kRows) {
        if (std::wcscmp(row.font, name) != 0) continue;
        const std::wstring path = FaceFile(row);
        if (path.empty()) {
            UE_LOGW("[font_letters] %ls: none of the %s group's font files is under the Windows Fonts folder", name, row.group);
            continue;
        }
        const size_t was = subs.size();
        if (!AppendSub(subs, row, path)) {
            // An engine allocation failed part way; what was already allocated for the element is leaked.
            subs.resize(was);
            UE_LOGW("[font_letters] %ls: the %s sub-typeface did not build and is left out", name, row.group);
            continue;
        }
        ++groups;
        runs += row.runCount;
    }
    if (groups == 0) {
        UE_LOGW("[font_letters] %ls is left as it is: no sub-typeface was built for it", name);
        return false;
    }
    if (!SR::ReplaceArray(font, lay::kFontComposite + lay::kCompSubs, subs.data(), groups, lay::kSubSize)) {
        // A failed engine allocation again: every element built above is leaked, and the font is not tried a second time.
        UE_LOGW("[font_letters] %ls: the sub-typeface array did not write", name);
        return false;
    }
    UE_LOGI("[font_letters] %ls: %d groups written, %d runs", name, groups, runs);
    return true;
}

// ---- the font cache reset ------------------------------------------------------------------------------------------------------

std::wstring CurrentLocale(void* lib, void* fn) {
    ue_wrap::ParamFrame f(fn);
    R::FString s{};
    if (!ue_wrap::Call(lib, f) || !f.GetRaw(L"ReturnValue", &s, sizeof(s)) || !s.Data) return {};
    std::wstring name(s.Data, s.Num > 0 ? static_cast<size_t>(s.Num - 1) : 0);
    R::EngineFree(s.Data);   // the engine allocated the returned string into our frame
    return name;
}

void SetLocale(void* lib, void* fn, const std::wstring& name) {
    ue_wrap::ParamFrame f(fn);
    const int32_t num = static_cast<int32_t>(name.size() + 1);
    const R::FString s{const_cast<wchar_t*>(name.c_str()), num, num};
    f.SetRaw(L"Culture", &s, sizeof(s));
    f.Set<bool>(L"SaveToConfig", false);
    ue_wrap::Call(lib, f);
}

// Slate keeps what it read of a composite font until its font cache is emptied, and a change of culture is what the engine
// itself empties it on (FSlateFontCache's handler). So the locale is changed and put back through the engine's
// KismetInternationalizationLibrary: only the locale (number and date forms) moves, for the length of this call, never the
// language, and SaveToConfig false keeps it out of the player's settings.
void ResetFontCache() {
    void* const cls = OI::ClassByName(L"KismetInternationalizationLibrary");
    void* const lib = cls ? OI::DefaultObjectOf(cls) : nullptr;
    void* const get = cls ? R::FindFunction(cls, L"GetCurrentLocale") : nullptr;
    void* const set = cls ? R::FindFunction(cls, L"SetCurrentLocale") : nullptr;
    const auto t0 = std::chrono::steady_clock::now();
    const std::wstring was = lib && get && set ? CurrentLocale(lib, get) : std::wstring{};
    if (was.empty()) {
        UE_LOGW("[font_letters] the letters stay boxes until the engine empties its font cache");
        return;
    }
    const std::wstring other = was == L"en-GB" ? L"en-US" : L"en-GB";
    SetLocale(lib, set, other);
    const bool there = CurrentLocale(lib, get) == other;
    if (!there) UE_LOGW("[font_letters] the letters stay boxes until the engine empties its font cache");
    SetLocale(lib, set, was);
    const std::wstring now = CurrentLocale(lib, get);
    if (now != was) {
        UE_LOGE("[font_letters] the locale was '%ls' and is now '%ls'", was.c_str(), now.c_str());
        return;
    }
    if (there)
        UE_LOGI("[font_letters] font cache reset in %.2f ms",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

// ---- the pending fonts ---------------------------------------------------------------------------------------------------------

void OnBorn(void*, void* obj, void* cls, int32_t index) {
    if (cls != g_fontClass) return;
    g_pending.push_back({obj, index});
}

void OnListed(void*, void* obj, int32_t index) { g_pending.push_back({obj, index}); }

// True when the entry is done with, false to look again next tick.
bool Settle(const Pending& p, bool& wrote) {
    // Gone, or its slot and address given to another object since it was listed.
    if (!R::IsLiveByIndex(p.obj, p.index) || R::ClassOf(p.obj) != g_fontClass) return true;
    if (R::SlotFlags(p.index) & R::slot_flags::NotYetReadable) return false;
    const int32_t flags =
        *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(p.obj) + P::off::UObject_ObjectFlags);
    if (flags & kRfNotLoaded) return false;
    if (flags & kRfClassDefaultObject) return true;
    const wchar_t* const name = TableName(p.obj);
    if (name && Write(p.obj, name)) {
        g_written.push_back(name);
        wrote = true;
    }
    return true;
}

// Once the object index is seeded and UFont is loaded: a birth listener, then the fonts already loaded.
bool Listen() {
    if (!OI::IsSeeded()) return false;
    g_fontClass = OI::ClassByName(L"Font");
    if (!g_fontClass || !OI::AddListener(OI::Listener{nullptr, &OnBorn, nullptr})) return false;
    OI::ForEachInstance(g_fontClass, &OnListed, nullptr);
    g_listening = true;
    return true;
}

}  // namespace

void Tick() {
    UE_ASSERT_GAME_THREAD("font_letters::Tick");
    if (!g_listening && !Listen()) return;
    if (g_pending.empty()) return;
    bool wrote = false;
    for (size_t i = 0; i < g_pending.size();) {
        const Pending p = g_pending[i];
        if (Settle(p, wrote)) g_pending.erase(g_pending.begin() + static_cast<std::ptrdiff_t>(i));
        else ++i;
    }
    // One reset for all the fonts written this tick.
    if (wrote) ResetFontCache();
}

bool Written(const wchar_t* name) {
    for (const wchar_t* const w : g_written)
        if (std::wcscmp(w, name) == 0) return true;
    return false;
}

}  // namespace ue_wrap::font_letters
