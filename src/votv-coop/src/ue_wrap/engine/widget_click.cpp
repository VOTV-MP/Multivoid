// ue_wrap/engine/widget_click.cpp -- see ue_wrap/engine/widget_click.h.

#include "ue_wrap/engine/widget_click.h"

#include "ue_wrap/actors/save_record.h"   // ReplaceArray: grows an engine TArray, the old buffer freed
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <cstdint>
#include <cwchar>
#include <iterator>
#include <unordered_map>
#include <vector>

namespace ue_wrap::widget_click {
namespace {

namespace R  = ue_wrap::reflection;
namespace F  = ue_wrap::facts;
namespace GT = ue_wrap::game_thread;

// The functions every bound delegate's entry names: native, never dispatched by the game.
UE_FACT_FN(kRowPrepass, "widget_click", L"Widget", L"ForceLayoutPrepass", Declared);
UE_FACT_FN(kRowInvalidate, "widget_click", L"Widget", L"InvalidateLayoutAndVolatility", Declared);
UE_FACT_FN(kRowReset, "widget_click", L"Widget", L"ResetCursor", Declared);

// An FScriptDelegate: a weak object pointer (slot index, slot serial) and the function's FName.
struct ScriptDelegate {
    int32_t   objectIndex;
    int32_t   objectSerial;
    R::FName  functionName;
};
static_assert(sizeof(ScriptDelegate) == 16, "FScriptDelegate is 16 bytes");

// The three silent functions, one interceptor each; a Target names its function by its index here.
constexpr int kFns = 3;
const F::Function* const kFnRow[kFns] = {&kRowPrepass, &kRowInvalidate, &kRowReset};
bool g_fnRegistered[kFns] = {false, false, false};

// The parameters a delegate's handler reads from the buffer, checked once against the live signature function before the first
// bind: the class that declares the delegate property (whose SignatureFunction is the live signature, so no function name is
// guessed), and the layout (the count, and the last one's name, offset and size).
struct Signature {
    const wchar_t* cls;
    size_t         count;
    const wchar_t* lastName;
    int32_t        lastOffset;
    int32_t        lastSize;
};
// ExpandableArea's OnExpansionChanged: (UExpandableArea* Area, bool bIsExpanded).
constexpr Signature kExpansionSig{L"ExpandableArea", 2, L"bIsExpanded", 8, 1};
// Slider's OnValueChanged: (float Value).
constexpr Signature kSliderSig{L"Slider", 1, L"Value", 0, 4};
// ScrollBox's OnUserScrolled: (float CurrentOffset).
constexpr Signature kScrollSig{L"ScrollBox", 1, L"CurrentOffset", 0, 4};
// ComboBoxString's OnSelectionChanged: (FString SelectedItem, ESelectInfo::Type SelectionType).
constexpr Signature kSelectionSig{L"ComboBoxString", 2, L"SelectionType", 16, 1};

// One delegate property and the silent function its entry names. A widget holds one delegate of each function's set (a
// button's click or a text box's commit or an area's expansion or a slider's value or a scroll box's scroll or a combo box's
// choice; a text box's change, a button's hover or its press; a button's unhover or its release), so (widget, function) says
// which fired. The press and the release take the functions the click probe measured them on (5 of 5 each, no foreign call).
struct Target {
    const wchar_t*   property;
    int              fn;
    void*            offClass;   // the class `off` was found in, found once per class
    int32_t          off;
    const Signature* sig = nullptr;   // checked before the first bind, when the handler reads the buffer
    int              sigState = -1;   // -1 not checked, 0 the live signature differs, 1 it matches
    int32_t          sizeOverride = -1;   // a red arm's wrong last-parameter size, -1 for the one in `sig`
};
constexpr int kTargets = 11;
Target g_target[kTargets] = {{L"OnClicked", 0, nullptr, -1},      {L"OnTextCommitted", 0, nullptr, -1},
                             {L"OnTextChanged", 1, nullptr, -1},  {L"OnHovered", 1, nullptr, -1},
                             {L"OnUnhovered", 2, nullptr, -1},    {L"OnPressed", 1, nullptr, -1},
                             {L"OnReleased", 2, nullptr, -1},     {L"OnExpansionChanged", 0, nullptr, -1, &kExpansionSig},
                             {L"OnValueChanged", 0, nullptr, -1, &kSliderSig},
                             {L"OnUserScrolled", 0, nullptr, -1, &kScrollSig},
                             {L"OnSelectionChanged", 0, nullptr, -1, &kSelectionSig}};

// True when the live signature function of `tg` (the delegate property's own SignatureFunction) has the layout a handler reads.
// A signature that does not resolve yet (the class is not loaded) is no answer and is asked again at the next bind, and says
// why; one that resolves and differs is final. The resolved name is logged once.
bool SignatureOk(Target& tg) {
    if (!tg.sig || tg.sigState == 1) return true;
    if (tg.sigState == 0) return false;
    void* const cls = R::FindClass(tg.sig->cls);
    if (!cls) {
        UE_LOGE("[widget_click] %ls: the class %ls is not loaded, so its signature cannot be read", tg.property, tg.sig->cls);
        return false;
    }
    void* const fn = R::PropertySignature(cls, tg.property);
    if (!fn) {
        UE_LOGE("[widget_click] %ls: %ls has no delegate property of that name with a signature function to read", tg.property,
                tg.sig->cls);
        return false;
    }
    const std::vector<R::ParamInfo> params = R::FunctionParams(fn);
    const bool ok = !params.empty() && params.size() == tg.sig->count && params.back().name == tg.sig->lastName &&
                    params.back().offset == tg.sig->lastOffset &&
                    params.back().size == (tg.sizeOverride >= 0 ? tg.sizeOverride : tg.sig->lastSize);
    tg.sigState = ok ? 1 : 0;
    const std::wstring name = R::ToString(R::NameOf(fn));
    if (ok)
        UE_LOGI("[widget_click] %ls: signature %ls confirmed (%zu parameters)", tg.property, name.c_str(), params.size());
    else
        UE_LOGE("[widget_click] %ls: the live signature %ls is not the one its handler reads (%zu parameters) -- no bind",
                tg.property, name.c_str(), params.size());
    return ok;
}

// True when `widget` is of the class whose signature `tg` checked: a widget of another class that carries a delegate of the same
// name (a SpinBox's OnValueChanged beside a Slider's) was never confirmed by that check.
bool OfSignatureClass(const Target& tg, void* widget) {
    if (!tg.sig) return true;
    void* const want = R::FindClass(tg.sig->cls);
    if (want && R::IsDescendantOfAny(R::ClassOf(widget), &want, 1)) return true;
    UE_LOGE("[widget_click] no bind: %p is a %ls, not a %ls, the class whose %ls signature was checked", widget,
            R::ClassNameOf(widget).c_str(), tg.sig->cls, tg.property);
    return false;
}

// A row outlives its Unbind with a null handler: the engine keeps the entry in the widget's delegate array, so the function
// stays this property's for the widget's life, and a bind of another property that shares it is refused.
struct Bound {
    CachedObjRef ref;
    int          target = -1;
    Handler      handler = nullptr;
};

// Keyed by the widget's address with the function's index in the low bits (a UObject is 8-byte aligned): the catcher's
// lookup on a foreign call is one hash probe however many rows are bound.
std::unordered_map<uintptr_t, Bound> g_table;
size_t g_sweepAt = 64;

uintptr_t KeyOf(void* widget, int fn) { return reinterpret_cast<uintptr_t>(widget) | static_cast<uintptr_t>(fn); }

int TargetOf(const wchar_t* property) {
    if (!property) return -1;
    for (int t = 0; t < kTargets; ++t)
        if (std::wcscmp(g_target[t].property, property) == 0) return t;
    return -1;
}

int32_t OffsetOf(int t, void* widget) {
    Target& tg = g_target[t];
    void* cls = R::ClassOf(widget);
    if (cls && cls != tg.offClass) {
        tg.off = R::FindPropertyOffset(cls, tg.property);
        tg.offClass = cls;
    }
    return tg.off;
}

// Dead widgets leave the table (a menu rebuilt, a widget collected). Swept when the table has doubled since the last
// sweep, so a long list rebuilt over and over costs a constant per bind.
void DropDead() {
    if (g_table.size() < g_sweepAt) return;
    for (auto it = g_table.begin(); it != g_table.end();)
        it = it->second.ref.Alive() ? std::next(it) : g_table.erase(it);
    g_sweepAt = std::max<size_t>(64, g_table.size() * 2);
}

// Pre-dispatch on function FN: a call on one of our bound widgets is its delegate, caught and cancelled; any other
// widget's call passes. One hash probe, and the identity is validated only on the row the probe found.
template <int FN>
bool OnCatcher(void* self, void* params) {
    const auto it = g_table.find(KeyOf(self, FN));
    if (it == g_table.end() || !it->second.handler || !it->second.ref.Is(self)) return false;
    it->second.handler(self, params);
    return true;
}

// Appends the entry naming `widget` and the function to the delegate array at `off`, unless it is already there.
bool AppendEntry(void* widget, int32_t off, const R::FName& fnName) {
    struct Header { ScriptDelegate* data; int32_t num; int32_t max; };
    const auto* hdr = reinterpret_cast<const Header*>(static_cast<const uint8_t*>(widget) + off);
    std::vector<ScriptDelegate> next;
    if (hdr->data && hdr->num > 0 && hdr->num <= hdr->max) next.assign(hdr->data, hdr->data + hdr->num);
    const int32_t idx = R::InternalIndexOf(widget);
    // An unbind leaves the engine's entry, so a re-bind finds it and adds nothing: one entry is one callback.
    for (const ScriptDelegate& d : next)
        if (d.objectIndex == idx && d.functionName.ComparisonIndex == fnName.ComparisonIndex &&
            d.functionName.Number == fnName.Number)
            return true;
    next.push_back(ScriptDelegate{idx, R::AllocateSlotSerial(idx), fnName});
    return save_record::ReplaceArray(widget, off, next.data(), static_cast<int32_t>(next.size()),
                                     static_cast<int32_t>(sizeof(ScriptDelegate)));
}

// The function's interceptor, registered on the first bind that names it.
bool Register(int fnIdx, const F::Resolved& fn) {
    if (g_fnRegistered[fnIdx]) return true;
    const GT::UFunctionInterceptor cb = fnIdx == 0 ? &OnCatcher<0> : fnIdx == 1 ? &OnCatcher<1> : &OnCatcher<2>;
    if (!GT::RegisterInterceptor(fn, cb)) return false;
    g_fnRegistered[fnIdx] = true;
    return true;
}

}  // namespace

bool BindDelegate(void* widget, const wchar_t* property, Handler handler) {
    if (!widget || !handler) return false;
    const int t = TargetOf(property);
    if (t < 0) {
        UE_LOGE("[widget_click] no bind: %ls is not a delegate this catcher knows", property ? property : L"(null)");
        return false;
    }
    if (!GT::IsGameThread()) {
        UE_LOGE("[widget_click] BindDelegate called off the game thread -- refused");
        return false;
    }
    DropDead();
    Target& tg = g_target[t];
    const uintptr_t key = KeyOf(widget, tg.fn);
    const auto have = g_table.find(key);
    if (have != g_table.end() && have->second.ref.Is(widget)) {
        if (have->second.target == t) {
            // The engine's entry is still in the widget's array, so a bind after an unbind only takes the row back.
            if (!have->second.handler) {
                have->second.handler = handler;
                UE_LOGI("[widget_click] re-bound %ls of %p", tg.property, widget);
            }
            return true;
        }
        UE_LOGE("[widget_click] %p holds or held %ls on the function %ls would use -- no bind", widget,
                g_target[have->second.target].property, tg.property);
        return false;
    }
    if (!SignatureOk(tg)) {
        UE_LOGE("[widget_click] no bind: the signature of %ls is not confirmed", tg.property);
        return false;
    }
    if (!OfSignatureClass(tg, widget)) return false;
    const int32_t off = OffsetOf(t, widget);
    const F::Resolved fn = F::Resolve(*kFnRow[tg.fn]);
    const R::FName name = fname_utils::StringToFName(kFnRow[tg.fn]->Name());
    if (off < 0 || !fn || name.ComparisonIndex == 0) {
        UE_LOGE("[widget_click] no bind (%ls@%d function=%d name=%d)", tg.property, off, fn ? 1 : 0,
                name.ComparisonIndex != 0 ? 1 : 0);
        return false;
    }
    if (!Register(tg.fn, fn)) {
        UE_LOGE("[widget_click] the interceptor was not taken -- no bind");
        return false;
    }
    if (!AppendEntry(widget, off, name)) {
        UE_LOGE("[widget_click] the %ls array of %p could not be grown -- no bind", tg.property, widget);
        return false;
    }
    Bound& row = g_table[key];   // replaces a dead widget's row at a reused address
    row.ref.Set(widget);
    row.target = t;
    row.handler = handler;
    UE_LOGI("[widget_click] bound %ls of %p (%zu bound)", tg.property, widget, g_table.size());
    return true;
}

bool BindClicked(void* button, Handler onClicked) { return BindDelegate(button, L"OnClicked", onClicked); }

void DevExpectLastSize(const wchar_t* property, int32_t size) {
    if (!GT::IsGameThread()) {
        UE_LOGE("[widget_click] DevExpectLastSize called off the game thread -- refused");
        return;
    }
    const int t = TargetOf(property);
    if (t < 0 || !g_target[t].sig) return;
    g_target[t].sizeOverride = size;
    g_target[t].sigState = -1;
}

bool SignatureRefused(const wchar_t* property) {
    const int t = TargetOf(property);
    return t >= 0 && g_target[t].sig && g_target[t].sigState == 0;
}

void UnbindDelegate(void* widget, const wchar_t* property) {
    if (!GT::IsGameThread()) {
        UE_LOGE("[widget_click] UnbindDelegate called off the game thread -- refused");
        return;
    }
    const int t = TargetOf(property);
    if (t < 0) return;
    const auto it = g_table.find(KeyOf(widget, g_target[t].fn));
    if (it != g_table.end() && it->second.target == t && it->second.ref.Raw() == widget) it->second.handler = nullptr;
}

void Unbind(void* widget) {
    if (!GT::IsGameThread()) {
        UE_LOGE("[widget_click] Unbind called off the game thread -- refused");
        return;
    }
    for (int fn = 0; fn < kFns; ++fn) {
        const auto it = g_table.find(KeyOf(widget, fn));
        if (it != g_table.end() && it->second.ref.Raw() == widget) it->second.handler = nullptr;
    }
}

void UnbindClicked(void* button) { UnbindDelegate(button, L"OnClicked"); }

}  // namespace ue_wrap::widget_click
