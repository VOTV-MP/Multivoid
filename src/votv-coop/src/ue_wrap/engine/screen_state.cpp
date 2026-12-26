// ue_wrap/engine/screen_state.cpp -- see ue_wrap/engine/screen_state.h.

#include "ue_wrap/engine/screen_state.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <vector>

namespace ue_wrap::engine {
namespace {

namespace R = reflection;
namespace P = profile;
namespace OI = object_index;

struct Counts {
    int live = 0;        // live instances, on the viewport or detached
    int onScreen = 0;    // of those, the ones IsInViewport answered true for
    int unreadable = 0;  // of those, the ones it could not be asked about
};

// The live instances of the class named `name`, listed from the object index (the caller has drained it). A slot that is
// dying or not yet readable and a class default are left out; the list is taken before any call, since a call runs
// engine code the index's callback must not.
std::vector<void*> LiveOf(const wchar_t* name) {
    std::vector<void*> out;
    void* cls = OI::ClassByName(name);
    if (!cls) return out;
    OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t index) {
        if (R::SlotFlags(index) & (R::slot_flags::Dying | R::slot_flags::NotYetReadable)) return;
        if (R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
        static_cast<std::vector<void*>*>(ctx)->push_back(obj);
    }, &out);
    return out;
}

// The widget's own IsInViewport. False when the question could not be asked: the function did not resolve, its frame is
// not valid, the call did not run, or its answer could not be read.
bool ReadInViewport(void* widget, bool& out) {
    void* fn = R::FindDispatchFunctionCached(R::ClassOf(widget), L"IsInViewport");
    if (!fn) return false;
    ParamFrame f(fn);
    return f.valid() && Call(widget, f) && f.GetRaw(L"ReturnValue", &out, static_cast<int32_t>(sizeof(out)));
}

// The live widgets of the class named `name`: a question that ran and answered false is off the viewport and counts
// nowhere, one that could not be asked is UNREADABLE.
Counts CountOnScreen(const wchar_t* name) {
    Counts out;
    for (void* w : LiveOf(name)) {
        if (!R::IsLive(w)) continue;
        ++out.live;
        bool onScreen = false;
        if (!ReadInViewport(w, onScreen)) {
            ++out.unreadable;
            continue;
        }
        if (onScreen) ++out.onScreen;
    }
    return out;
}

}  // namespace

bool TakeDownGameOver() {
    if (!OI::IsSeeded() || OI::DrainAll() == SIZE_MAX) return false;
    bool clear = true;
    // The actor first: its tick writes its widget.
    for (void* a : LiveOf(P::name::GameOverClass))
        if (R::IsLive(a) && !DestroyActor(a)) clear = false;
    for (void* w : LiveOf(P::name::GameOverScreenWidgetClass)) {
        if (!R::IsLive(w)) continue;
        bool on = false;
        if (!ReadInViewport(w, on)) {
            clear = false;
            continue;
        }
        if (!on) continue;
        void* fn = R::FindDispatchFunctionCached(R::ClassOf(w), L"RemoveFromParent");
        if (fn) {
            ParamFrame f(fn);
            if (f.valid()) Call(w, f);
        }
        if (!ReadInViewport(w, on) || on) clear = false;
    }
    return clear;
}

ScreenState ReadScreenState() {
    ScreenState s;
    s.listed = OI::IsSeeded() && OI::DrainAll() != SIZE_MAX;
    if (s.listed) {
        const Counts black = CountOnScreen(P::name::BlackScreenWidgetClass);
        s.blackLive = black.live;
        s.blackOnScreen = black.onScreen;
        s.blackUnreadable = black.unreadable;
        for (void* a : LiveOf(P::name::GameOverClass)) s.gameOverLive += R::IsLive(a) ? 1 : 0;
        const Counts gameOver = CountOnScreen(P::name::GameOverScreenWidgetClass);
        s.gameOverOnScreen = gameOver.onScreen;
        s.gameOverUnreadable = gameOver.unreadable;
        const Counts blur = CountOnScreen(P::name::BloodLossBlurWidgetClass);
        s.blurOnScreen = blur.onScreen;
        s.blurUnreadable = blur.unreadable;
    }
    void* pcm = world_singleton::Find(P::name::PlayerCameraManagerClass);
    if (!pcm || !R::IsLive(pcm)) return s;
    void* cls = R::ClassOf(pcm);
    auto* base = static_cast<uint8_t*>(pcm);
    const int32_t ownerOff = R::FindPropertyOffset(cls, L"PCOwner");
    void* pc = ownerOff >= 0 ? *reinterpret_cast<void* const*>(base + ownerOff) : nullptr;
    void* getViewTarget = (pc && R::IsLive(pc)) ? R::FindDispatchFunctionCached(R::ClassOf(pc), L"GetViewTarget") : nullptr;
    if (getViewTarget) {
        ParamFrame f(getViewTarget);
        if (f.valid() && Call(pc, f)) {
            void* target = f.Get<void*>(L"ReturnValue");
            if (target && R::IsLive(target)) s.viewTarget = R::ClassNameOf(target);
        }
    }
    return s;
}

}  // namespace ue_wrap::engine
