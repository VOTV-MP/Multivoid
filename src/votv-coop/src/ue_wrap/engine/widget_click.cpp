// ue_wrap/engine/widget_click.cpp -- see ue_wrap/engine/widget_click.h.

#include "ue_wrap/engine/widget_click.h"

#include "ue_wrap/actors/save_record.h"   // ReplaceArray: grows an engine TArray, the old buffer freed
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <cwchar>
#include <vector>

namespace ue_wrap::widget_click {
namespace {

namespace R  = ue_wrap::reflection;
namespace F  = ue_wrap::facts;
namespace GT = ue_wrap::game_thread;

// The functions every bound delegate's entry names: native, never dispatched by the game.
UE_FACT_FN(kRowPrepass, "widget_click", L"Widget", L"ForceLayoutPrepass", Declared);
UE_FACT_FN(kRowInvalidate, "widget_click", L"Widget", L"InvalidateLayoutAndVolatility", Declared);

// An FScriptDelegate: a weak object pointer (slot index, slot serial) and the function's FName.
struct ScriptDelegate {
    int32_t   objectIndex;
    int32_t   objectSerial;
    R::FName  functionName;
};
static_assert(sizeof(ScriptDelegate) == 16, "FScriptDelegate is 16 bytes");

// One delegate property and the silent function its entry names. Two delegates of one widget never share a function,
// so (widget, target) says which fired.
struct Target {
    const wchar_t*     property;
    const F::Function* row;
    void*              offClass;   // the class `off` was found in, found once per class
    int32_t            off;
    bool               registered;
};
constexpr int kTargets = 3;
Target g_target[kTargets] = {{L"OnClicked", &kRowPrepass, nullptr, -1, false},
                             {L"OnTextCommitted", &kRowPrepass, nullptr, -1, false},
                             {L"OnTextChanged", &kRowInvalidate, nullptr, -1, false}};

struct Bound {
    CachedObjRef ref;
    int          target = -1;
    Handler      handler = nullptr;
};

Bound g_table[kMaxBound];
int   g_count = 0;
bool  g_fullSaid = false;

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

int IndexOf(void* widget, int target) {
    for (int i = 0; i < g_count; ++i)
        if (g_table[i].target == target && g_table[i].ref.Raw() == widget) return i;
    return -1;
}

// Dead widgets leave the table (a menu rebuilt, a widget collected); the survivors keep their order.
void DropDead() {
    int keep = 0;
    for (int i = 0; i < g_count; ++i)
        if (g_table[i].ref.Alive()) g_table[keep++] = g_table[i];
    for (int i = keep; i < g_count; ++i) g_table[i] = Bound{};
    g_count = keep;
}

// Pre-dispatch on a target function: a call on one of our bound widgets is its delegate, caught and cancelled; any
// other widget's call passes. The scan compares pointers first and validates only the one that matches. The row of
// the target is the function this instantiation intercepts, so a widget bound to the other function is not caught here.
template <int FN>
bool OnCatcher(void* self, void* params) {
    if (!GT::IsGameThread()) return false;
    for (int i = 0; i < g_count; ++i) {
        if (g_target[g_table[i].target].row != (FN == 0 ? &kRowPrepass : &kRowInvalidate)) continue;
        if (!g_table[i].ref.Is(self)) continue;
        g_table[i].handler(self, params);
        return true;
    }
    return false;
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

// The target's interceptor, registered on its first bind.
bool Register(Target& tg, const F::Resolved& fn) {
    if (tg.registered) return true;
    const bool prepass = tg.row == &kRowPrepass;
    if (!GT::RegisterInterceptor(fn, prepass ? &OnCatcher<0> : &OnCatcher<1>)) return false;
    tg.registered = true;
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
    if (IndexOf(widget, t) >= 0) return true;
    if (g_count >= kMaxBound) {
        if (!g_fullSaid) UE_LOGE("[widget_click] the table holds %d live delegates -- no bind", kMaxBound);
        g_fullSaid = true;
        return false;
    }
    Target& tg = g_target[t];
    const int32_t off = OffsetOf(t, widget);
    const F::Resolved fn = F::Resolve(*tg.row);
    const R::FName name = fname_utils::StringToFName(tg.row->Name());
    if (off < 0 || !fn || name.ComparisonIndex == 0) {
        UE_LOGE("[widget_click] no bind (%ls@%d function=%d name=%d)", tg.property, off, fn ? 1 : 0,
                name.ComparisonIndex != 0 ? 1 : 0);
        return false;
    }
    if (!Register(tg, fn)) {
        UE_LOGE("[widget_click] the interceptor was not taken -- no bind");
        return false;
    }
    if (!AppendEntry(widget, off, name)) {
        UE_LOGE("[widget_click] the %ls array of %p could not be grown -- no bind", tg.property, widget);
        return false;
    }
    g_table[g_count].ref.Set(widget);
    g_table[g_count].target = t;
    g_table[g_count].handler = handler;
    ++g_count;
    UE_LOGI("[widget_click] bound %ls of %p (%d bound)", tg.property, widget, g_count);
    return true;
}

bool BindClicked(void* button, Handler onClicked) { return BindDelegate(button, L"OnClicked", onClicked); }

void UnbindDelegate(void* widget, const wchar_t* property) {
    if (!GT::IsGameThread()) {
        UE_LOGE("[widget_click] UnbindDelegate called off the game thread -- refused");
        return;
    }
    const int t = TargetOf(property);
    if (t < 0) return;
    const int i = IndexOf(widget, t);
    if (i < 0) return;
    g_table[i] = g_table[g_count - 1];
    g_table[g_count - 1] = Bound{};
    --g_count;
}

void UnbindClicked(void* button) { UnbindDelegate(button, L"OnClicked"); }

}  // namespace ue_wrap::widget_click
