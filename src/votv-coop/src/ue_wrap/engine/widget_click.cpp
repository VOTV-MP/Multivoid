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
#include <vector>

namespace ue_wrap::widget_click {
namespace {

namespace R  = ue_wrap::reflection;
namespace F  = ue_wrap::facts;
namespace GT = ue_wrap::game_thread;

// The function every bound button's OnClicked entry names: native, never dispatched by the game.
UE_FACT_FN(kRowCatcher, "widget_click", L"Widget", L"ForceLayoutPrepass", Declared);

// An FScriptDelegate: a weak object pointer (slot index, slot serial) and the function's FName.
struct ScriptDelegate {
    int32_t   objectIndex;
    int32_t   objectSerial;
    R::FName  functionName;
};
static_assert(sizeof(ScriptDelegate) == 16, "FScriptDelegate is 16 bytes");

struct Bound {
    CachedObjRef ref;
    void       (*onClicked)(void* button);
};

Bound g_table[kMaxBound];
int   g_count = 0;
bool  g_registered = false;
bool  g_fullSaid = false;

// OnClicked's offset in the button's class, found once per class.
void*   g_offClass = nullptr;
int32_t g_off = -1;

int32_t ClickedOffset(void* button) {
    void* cls = R::ClassOf(button);
    if (cls && cls != g_offClass) {
        g_off = R::FindPropertyOffset(cls, L"OnClicked");
        g_offClass = cls;
    }
    return g_off;
}

int IndexOf(void* button) {
    for (int i = 0; i < g_count; ++i)
        if (g_table[i].ref.Raw() == button) return i;
    return -1;
}

// Dead buttons leave the table (a menu rebuilt, a widget collected); the survivors keep their order.
void DropDead() {
    int keep = 0;
    for (int i = 0; i < g_count; ++i)
        if (g_table[i].ref.Alive()) g_table[keep++] = g_table[i];
    for (int i = keep; i < g_count; ++i) g_table[i] = Bound{};
    g_count = keep;
}

// Pre-dispatch on ForceLayoutPrepass: a call on one of our buttons is its click, caught and cancelled; any other
// widget's call passes. The scan compares pointers first and validates only the one that matches.
bool OnCatcher(void* self, void* /*params*/) {
    if (!GT::IsGameThread()) return false;
    for (int i = 0; i < g_count; ++i) {
        if (!g_table[i].ref.Is(self)) continue;
        g_table[i].onClicked(self);
        return true;
    }
    return false;
}

// Appends the entry naming `button` and the catcher to the OnClicked array at `off`, unless it is already there.
bool AppendEntry(void* button, int32_t off, const R::FName& fnName) {
    struct Header { ScriptDelegate* data; int32_t num; int32_t max; };
    const auto* hdr = reinterpret_cast<const Header*>(static_cast<const uint8_t*>(button) + off);
    std::vector<ScriptDelegate> next;
    if (hdr->data && hdr->num > 0 && hdr->num <= hdr->max) next.assign(hdr->data, hdr->data + hdr->num);
    const int32_t idx = R::InternalIndexOf(button);
    // An unbind leaves the engine's entry, so a re-bind finds it and adds nothing: one entry is one callback.
    for (const ScriptDelegate& d : next)
        if (d.objectIndex == idx && d.functionName.ComparisonIndex == fnName.ComparisonIndex &&
            d.functionName.Number == fnName.Number)
            return true;
    next.push_back(ScriptDelegate{idx, R::AllocateSlotSerial(idx), fnName});
    return save_record::ReplaceArray(button, off, next.data(), static_cast<int32_t>(next.size()),
                                     static_cast<int32_t>(sizeof(ScriptDelegate)));
}

}  // namespace

bool BindClicked(void* button, void (*onClicked)(void* button)) {
    if (!button || !onClicked) return false;
    if (!GT::IsGameThread()) {
        UE_LOGE("[widget_click] BindClicked called off the game thread -- refused");
        return false;
    }
    DropDead();
    if (IndexOf(button) >= 0) return true;
    if (g_count >= kMaxBound) {
        if (!g_fullSaid) UE_LOGE("[widget_click] the table holds %d live buttons -- no bind", kMaxBound);
        g_fullSaid = true;
        return false;
    }
    const int32_t off = ClickedOffset(button);
    const F::Resolved fn = F::Resolve(kRowCatcher);
    const R::FName name = fname_utils::StringToFName(kRowCatcher.Name());
    if (off < 0 || !fn || name.ComparisonIndex == 0) {
        UE_LOGE("[widget_click] no bind (OnClicked@%d function=%d name=%d)", off, fn ? 1 : 0,
                name.ComparisonIndex != 0 ? 1 : 0);
        return false;
    }
    if (!g_registered) {
        if (!GT::RegisterInterceptor(fn, &OnCatcher)) {
            UE_LOGE("[widget_click] the interceptor was not taken -- no bind");
            return false;
        }
        g_registered = true;
    }
    if (!AppendEntry(button, off, name)) {
        UE_LOGE("[widget_click] the OnClicked array of %p could not be grown -- no bind", button);
        return false;
    }
    g_table[g_count].ref.Set(button);
    g_table[g_count].onClicked = onClicked;
    ++g_count;
    UE_LOGI("[widget_click] bound OnClicked of %p (%d bound)", button, g_count);
    return true;
}

void UnbindClicked(void* button) {
    if (!GT::IsGameThread()) {
        UE_LOGE("[widget_click] UnbindClicked called off the game thread -- refused");
        return;
    }
    const int i = IndexOf(button);
    if (i < 0) return;
    g_table[i] = g_table[g_count - 1];
    g_table[g_count - 1] = Bound{};
    --g_count;
}

}  // namespace ue_wrap::widget_click
