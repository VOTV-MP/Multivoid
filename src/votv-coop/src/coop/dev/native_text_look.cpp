// coop/dev/native_text_look.cpp -- see coop/dev/native_text_look.h for WHY.

#include "coop/dev/native_text_look.h"

#include "ui/native_text_field.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/safe_read.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>

namespace coop::dev::native_text_look {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace FT = ue_wrap::ftext_utils;
namespace P  = ue_wrap::profile;
namespace NF = ui::native_text_field;

constexpr wchar_t kHint[]  = L"Enter an address [IP:Port]";
constexpr wchar_t kValue[] = L"192.168.0.10:7777";
constexpr int     kFieldMax = 64;
constexpr float   kFieldWidthPx = 320.f;

// A box that never reports a size is not waited on for ever.
constexpr int kLayoutBound = 120;
// The fallback when the geometry cannot be read at all, and the settle budget the browser selftest trusts.
constexpr int kBlindLayoutTicks = 3;
constexpr int kSettleTicks = 8;
// The hold for the camera: a length of time to be photographed in, not a verdict's bound.
constexpr ULONGLONG kHoldMs = 20000;

constexpr size_t kDonorsListed = 24;
constexpr int    kChainHops = 8;
// The nested structs the style is made of, walked to this depth and this count: both measured to be enough for
// an FEditableTextBoxStyle, and a bound against a cyclic reflection.
constexpr int kStructDepth = 3;
constexpr int kStructsLogged = 24;

// The one brush at the start of the member being copied: CloneStyle zeroes its unreflected handle.
constexpr size_t kOneBrush[1] = {0};

enum class Phase { Idle, Layout, Settle, Hold, Done };
Phase   g_phase = Phase::Idle;
void*   g_panel = nullptr;     // set once the fields are on it
void*   g_a = nullptr;         // the unstyled box
void*   g_b = nullptr;         // the box styled from a game box
NF::Field* g_c = nullptr;      // our hand-built field
int     g_waited = 0;
int     g_geometry = 0;        // 0 undecided, 1 readable, 2 unreadable
ULONGLONG g_holdStart = 0;
int     g_donors = 0;
bool    g_walked = false;

std::vector<std::wstring> g_seen;
int g_logged = 0;

// ---- the style struct, named by reflection -------------------------------------------------------------------

// A member's type as a word: its property class, and for a struct or an array the type inside it.
std::wstring TypeWord(void* st, const std::wstring& name, void** inner) {
    *inner = nullptr;
    int32_t off = -1;
    std::wstring cls;
    R::PropertyOffsetAndClass(st, name.c_str(), off, cls);
    if (cls == L"StructProperty") {
        void* in = R::PropertyInnerStruct(st, name.c_str());
        *inner = in;
        if (!in) return cls + L"<unresolved>";
        wchar_t b[128];
        std::swprintf(b, sizeof(b) / sizeof(b[0]), L"StructProperty<%ls size=0x%X>",
                      R::ToString(R::NameOf(in)).c_str(), static_cast<unsigned>(R::StructSize(in)));
        return b;
    }
    if (cls == L"ArrayProperty") {
        std::wstring elem, structName;
        if (R::ArrayElementType(st, name.c_str(), elem, structName))
            return cls + L"<" + elem + (structName.empty() ? L"" : L" " + structName) + L">";
    }
    return cls.empty() ? std::wstring(L"?") : cls;
}

// One line per member, a line per unreflected gap (where a shared pointer sits), then the nested structs once each.
void LogStruct(void* st, int depth) {
    if (!st || g_logged >= kStructsLogged) return;
    const std::wstring sn = R::ToString(R::NameOf(st));
    for (const std::wstring& s : g_seen)
        if (s == sn) return;
    g_seen.push_back(sn);
    ++g_logged;

    const std::vector<R::StructFieldInfo> fields = R::EnumerateStructFields(st);
    const int32_t total = R::StructSize(st);
    UE_LOGW("[native_text_look] struct %ls size=0x%X members=%zu", sn.c_str(), static_cast<unsigned>(total),
            fields.size());
    int32_t end = 0;
    std::vector<void*> nested;
    for (const R::StructFieldInfo& f : fields) {
        if (f.offset > end)
            UE_LOGW("[native_text_look]   gap 0x%X..0x%X unreflected (%d bytes)", static_cast<unsigned>(end),
                    static_cast<unsigned>(f.offset), f.offset - end);
        void* inner = nullptr;
        const std::wstring type = TypeWord(st, f.name, &inner);
        UE_LOGW("[native_text_look]   %ls off=0x%X size=0x%X type=%ls", f.name.c_str(),
                static_cast<unsigned>(f.offset), static_cast<unsigned>(f.size), type.c_str());
        end = (std::max)(end, f.offset + f.size);
        if (inner && depth < kStructDepth) nested.push_back(inner);
    }
    if (total > end)
        UE_LOGW("[native_text_look]   gap 0x%X..0x%X unreflected (%d bytes)", static_cast<unsigned>(end),
                static_cast<unsigned>(total), total - end);
    for (void* n : nested) LogStruct(n, depth + 1);
}

// The WidgetStyle property and the struct behind it. False when the struct cannot be walked.
bool LogReflection(void* cls, void** styleOut) {
    *styleOut = nullptr;
    const int32_t off = R::FindPropertyOffset(cls, L"WidgetStyle");
    void* st = R::PropertyInnerStruct(cls, L"WidgetStyle");
    if (off < 0 || !st) {
        UE_LOGE("[native_text_look] WidgetStyle property offset=%d struct=%s: it cannot be walked", off,
                st ? "resolved" : "NOT resolved");
        return false;
    }
    UE_LOGW("[native_text_look] WidgetStyle property: offset=0x%X struct=%ls size=0x%X", static_cast<unsigned>(off),
            R::ToString(R::NameOf(st)).c_str(), static_cast<unsigned>(R::StructSize(st)));
    LogStruct(st, 0);
    *styleOut = st;
    return !R::EnumerateStructFields(st).empty();
}

// ---- the game's own text boxes ---------------------------------------------------------------------------------

// Every live EditableTextBox that is not ours, once: the widgets that own it, and whether it sits in a live tree
// (an owner that is a Blueprint widget INSTANCE, whose class name ends `_C`, where a template's owner is the
// generated class itself, and a slot in a panel). `chosen` is the first in a live tree, else the first of all.
int ListDonors(void* panel, void** chosen, bool* chosenInTree) {
    *chosen = nullptr;
    *chosenInTree = false;
    const std::vector<void*> all = R::FindObjectsByClass(L"EditableTextBox");
    int foreign = 0, ours = 0;
    void* firstAny = nullptr;
    void* firstInTree = nullptr;
    for (void* obj : all) {
        if (!obj || !R::IsLive(obj)) continue;
        std::wstring chain;
        bool instance = false, mine = false;
        void* o = R::OuterOf(obj);
        for (int hop = 0; o && hop < kChainHops; ++hop, o = R::OuterOf(o)) {
            if (o == panel) { mine = true; break; }
            const std::wstring cn = R::ClassNameOf(o);
            if (cn.size() > 2 && cn.compare(cn.size() - 2, 2, L"_C") == 0) instance = true;
            if (!chain.empty()) chain += L" < ";
            chain += cn + L":" + R::ToString(R::NameOf(o));
        }
        if (mine) { ++ours; continue; }
        void* slot = nullptr;
        ue_wrap::SafeReadBytes(reinterpret_cast<const uint8_t*>(obj) + P::off::UWidget_Slot, &slot, sizeof(slot));
        const bool inTree = instance && slot != nullptr;
        ++foreign;
        if (static_cast<size_t>(foreign) <= kDonorsListed)
            UE_LOGW("[native_text_look] donor %d: %ls class=%ls inTree=%d (owner instance=%d slot=%d) chain: %ls",
                    foreign, R::ToString(R::NameOf(obj)).c_str(), R::ClassNameOf(obj).c_str(), inTree ? 1 : 0,
                    instance ? 1 : 0, slot ? 1 : 0, chain.c_str());
        if (!firstAny) firstAny = obj;
        if (!firstInTree && inTree) firstInTree = obj;
    }
    UE_LOGW("[native_text_look] donors: %d game text boxes listed (%zu shown), %d of ours skipped", foreign,
            (std::min)(static_cast<size_t>(foreign), kDonorsListed), ours);
    *chosen = firstInTree ? firstInTree : firstAny;
    *chosenInTree = firstInTree != nullptr;
    return foreign;
}

// ---- the style, written member by member -------------------------------------------------------------------------

struct CopyStats {
    int brushes = 0, plain = 0, nested = 0, fontPlain = 0;
    std::string skipped;
};

// A member that is plain data or a bare object pointer: copied by its own size, which touches no shared pointer.
bool IsPlain(const std::wstring& cls) {
    static const wchar_t* const kPlain[] = {L"FloatProperty",  L"DoubleProperty", L"IntProperty",   L"Int64Property",
                                            L"UInt32Property", L"UInt16Property", L"Int16Property", L"Int8Property",
                                            L"ByteProperty",   L"EnumProperty",   L"BoolProperty",  L"NameProperty",
                                            L"ObjectProperty", L"ClassProperty"};
    for (const wchar_t* p : kPlain)
        if (cls == p) return true;
    return false;
}

// Every REFLECTED member of `st` from `src` to `dst` (both the struct's base). A brush goes through CloneStyle,
// which zeroes its unreflected handle; a nested struct is walked, so the font's own members are written one by one
// and the font's shared pointer is never read or written; anything that holds a refcount (text, string, array) is
// left as the box built it, and named.
void CopyMembers(void* st, uint8_t* dst, uint8_t* src, int depth, bool inFont, CopyStats& c) {
    for (const R::StructFieldInfo& f : R::EnumerateStructFields(st)) {
        int32_t off = -1;
        std::wstring cls;
        R::PropertyOffsetAndClass(st, f.name.c_str(), off, cls);
        const size_t at = static_cast<size_t>(f.offset);
        if (cls == L"StructProperty") {
            void* inner = R::PropertyInnerStruct(st, f.name.c_str());
            const std::wstring in = inner ? R::ToString(R::NameOf(inner)) : std::wstring();
            if (in == L"SlateBrush" && static_cast<size_t>(f.size) == P::off::FSlateBrush_Size) {
                U::CloneStyle(dst, at, src, at, P::off::FSlateBrush_Size, kOneBrush, 1);
                ++c.brushes;
            } else if (inner && depth < kStructDepth) {
                ++c.nested;
                CopyMembers(inner, dst + at, src + at, depth + 1, inFont || in == L"SlateFontInfo", c);
            } else {
                c.skipped += std::string(" ") + std::to_string(f.offset) + "(struct)";
            }
        } else if (IsPlain(cls) && f.size > 0) {
            std::memcpy(dst + at, src + at, static_cast<size_t>(f.size));
            ++c.plain;
            if (inFont) ++c.fontPlain;
        } else {
            c.skipped += std::string(" ") + std::to_string(f.offset) + "(" +
                         std::string(cls.begin(), cls.end()) + ")";
        }
    }
}

// ---- the three fields ----------------------------------------------------------------------------------------------

bool SetBoxText(void* box, const wchar_t* fn, const wchar_t* value) {
    void* f = R::FindDispatchFunction(R::ClassOf(box), fn, nullptr);
    unsigned char text[FT::kFTextSize]{};
    if (!f || !FT::MintFText(value, text)) return false;
    ue_wrap::ParamFrame frame(f);
    if (!frame.SetRaw(L"InText", text, static_cast<int32_t>(sizeof(text)))) return false;
    return ue_wrap::Call(box, frame);
}

// A box on the panel with the hint and value of the browser's address field. A style is written before the box is
// attached, since UMG bakes WidgetStyle into the Slate widget when it attaches.
void* SpawnBox(void* panel, void* cls, void* donor, void* styleStruct, int32_t styleOff, CopyStats* stats) {
    void* box = E::SpawnUObject(cls, panel);
    if (!box) return nullptr;
    if (donor) {
        CopyMembers(styleStruct, reinterpret_cast<uint8_t*>(box) + styleOff,
                    reinterpret_cast<uint8_t*>(donor) + styleOff, 0, false, *stats);
    }
    if (!U::AddChild(panel, box)) return nullptr;
    E::SetWidgetVisibility(box, 0);   // ESlateVisibility::Visible
    SetBoxText(box, L"SetHintText", kHint);
    SetBoxText(box, L"SetText", kValue);
    return box;
}

std::string SizeOf(void* w) {
    ue_wrap::FVector2D sz{};
    char b[40];
    if (!w || !U::WidgetLocalSize(w, sz)) return "n/a";
    std::snprintf(b, sizeof(b), "%.0fx%.0f", sz.X, sz.Y);
    return b;
}

void RemoveAll() {
    if (g_panel) {
        if (g_a) U::RemoveChild(g_panel, g_a);
        if (g_b) U::RemoveChild(g_panel, g_b);
        if (g_c && NF::Box(g_c)) U::RemoveChild(g_panel, NF::Box(g_c));
    }
    NF::Release(g_c);
    g_a = g_b = nullptr;
    g_c = nullptr;
    g_panel = nullptr;
}

void Verdict(const char* why) {
    g_phase = Phase::Done;
    if (why) {
        UE_LOGE("[native_text_look] INVALID -- %s", why);
        UE_LOGW("rig: VERDICT native_text_look INVALID -- %s", why);
        return;
    }
    UE_LOGW("rig: VERDICT native_text_look PASS -- %d donors; style read", g_donors);
}

// The three fields stay up for the shot: none of this judges the look, the maintainer does from the picture.
void Build(void* panel) {
    void* cls = R::FindClass(L"EditableTextBox");
    if (!cls) { Verdict("class EditableTextBox does not resolve"); return; }

    void* styleStruct = nullptr;
    g_walked = LogReflection(cls, &styleStruct);
    void* donor = nullptr;
    bool inTree = false;
    g_donors = ListDonors(panel, &donor, &inTree);

    g_a = SpawnBox(panel, cls, nullptr, nullptr, 0, nullptr);
    const int32_t styleOff = R::FindPropertyOffset(cls, L"WidgetStyle");
    const char* skipB = nullptr;
    if (!g_walked)                                            skipB = "the style struct could not be walked";
    else if (!donor)                                          skipB = "no game text box to copy from";
    else if (R::FindPropertyOffset(R::ClassOf(donor), L"WidgetStyle") != styleOff)
                                                              skipB = "the donor's WidgetStyle sits elsewhere";
    if (skipB) {
        UE_LOGW("[native_text_look] styled box (b) SKIPPED -- %s", skipB);
    } else {
        CopyStats stats;
        g_b = SpawnBox(panel, cls, donor, styleStruct, styleOff, &stats);
        UE_LOGW("[native_text_look] styled box (b) from %ls (%s): brushes=%d plain=%d nested=%d fontPlain=%d "
                "skipped:%s",
                R::ToString(R::NameOf(donor)).c_str(), inTree ? "in a live tree" : "NOT in a live tree",
                stats.brushes, stats.plain, stats.nested, stats.fontPlain,
                stats.skipped.empty() ? " none" : stats.skipped.c_str());
    }
    g_c = NF::Create(panel, kHint, kFieldMax, kFieldWidthPx);
    if (g_c) NF::SetText(g_c, "192.168.0.10:7777");
    else     UE_LOGE("[native_text_look] our hand-built field (c) did not build");

    g_panel = panel;
    if (!g_a) { Verdict("the unstyled box would not spawn or attach"); RemoveAll(); return; }
    g_waited = 0;
    g_geometry = 0;
    g_phase = Phase::Layout;
}

bool LaidOut() {
    ++g_waited;
    ue_wrap::FVector2D sz{};
    if (g_geometry == 0) g_geometry = U::WidgetLocalSize(g_a, sz) ? 1 : 2;
    else if (g_geometry == 1) U::WidgetLocalSize(g_a, sz);
    if (g_geometry == 2) return g_waited >= kBlindLayoutTicks;
    return sz.X > 0.f && sz.Y > 0.f;
}

}  // namespace

void Tick(void* panel) {
    if (g_phase == Phase::Done) return;
    if (g_panel && panel != g_panel) {
        // The screen was rebuilt or closed: the fields died with it, so nothing is dispatched into them.
        NF::Release(g_c);
        g_a = g_b = nullptr;
        g_c = nullptr;
        g_panel = nullptr;
        Verdict(panel ? "the screen was rebuilt while the fields were up" : "the screen was closed while the fields were up");
        return;
    }
    switch (g_phase) {
        case Phase::Idle:
            if (panel) Build(panel);
            return;
        case Phase::Layout:
            if (LaidOut()) { g_phase = Phase::Settle; g_waited = 0; return; }
            if (g_waited >= kLayoutBound) {
                RemoveAll();
                Verdict("the box never reported a non-zero size (is the browser shown?)");
            }
            return;
        case Phase::Settle:
            if (++g_waited < kSettleTicks) return;
            UE_LOGW("[native_text_look] sizes: a(unstyled)=%s b(styled)=%s c(hand-built)=%s", SizeOf(g_a).c_str(),
                    SizeOf(g_b).c_str(), SizeOf(g_c ? NF::Box(g_c) : nullptr).c_str());
            UE_LOGW("rig: SHOT-READY native_text_look");
            g_holdStart = ::GetTickCount64();
            g_phase = Phase::Hold;
            return;
        case Phase::Hold:
            if (::GetTickCount64() - g_holdStart < kHoldMs) return;
            RemoveAll();
            Verdict(g_walked ? nullptr : "the WidgetStyle struct could not be walked");
            return;
        case Phase::Done:
            return;
    }
}

}  // namespace coop::dev::native_text_look
