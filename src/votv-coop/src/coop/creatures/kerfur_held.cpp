// coop/creatures/kerfur_held.cpp -- see coop/creatures/kerfur_held.h.

#include "coop/creatures/kerfur_held.h"

#include "coop/creatures/kerfur_command_take.h"  // OnPropBound, Forget
#include "coop/dev/omega_red.h"             // [dev] the red arms of the Omega's copy
#include "coop/element/element.h"
#include "coop/element/quiescence_drain.h"  // SupersedePosCorrection: the hand is the newest place
#include "coop/element/registry.h"
#include "coop/player/hand_item.h"          // MakeDisplay
#include "coop/props/prop_echo_suppress.h"  // MarkIncomingDestroy
#include "coop/props/remote_prop.h"         // ResolveLiveActorByEid

#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/actors/prop_flags.h"  // CallSetPropProps
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"       // SetActorEnableCollision
#include "ue_wrap/engine/engine_anim.h"       // CharacterMesh
#include "ue_wrap/engine/engine_component.h"  // SetAnimTickAlways
#include "ue_wrap/engine/engine_pawn.h"  // DestroyActor

#include <unordered_map>
#include <vector>

namespace coop::kerfur_held {
namespace {

namespace K = ue_wrap::kerfur;

struct Held {
    ue_wrap::CachedObjRef copy;
    uint32_t kerfurEid = 0;
    uint32_t wanted = 0;  // the prop's element id
    ue_wrap::CachedObjRef prop;  // its mirror, on its way into the hand
    uint8_t frames = 0;          // until it is put there; 0 when none is
};

// The engine poses no skeleton that is not on the screen, so the hands of a copy nobody looks at stand where its mesh
// was made. The posing is turned on at the word and runs in the next frame, after this tick: the second tick reads it.
constexpr uint8_t kPosedFrames = 2;
std::vector<Held> g_held;

// [dev] omega_red=order: the binds held back until a copy wants them.
std::unordered_map<uint32_t, ue_wrap::CachedObjRef> g_heldBack;
uint32_t g_lastPutEid = 0;  // [dev]

size_t IndexOf(void* copy) {
    for (size_t i = 0; i < g_held.size(); ++i)
        if (g_held[i].copy.Is(copy)) return i;
    return g_held.size();
}

// What the copy holds leaves its hand. An actor with no element id is the copy its save loaded, which goes, its destroy
// marked so that it is not sent; one with an id is a mirror, set loose for its own lane to move.
void Release(void* copy) {
    void* const held = K::HeldObject(copy);
    if (!held) return;
    const bool mirror = coop::element::Registry::Get().EidForActor(held) != coop::element::kInvalidId;
    bool ran = K::LetGoShown(copy);
    if (mirror) {
        ran = ue_wrap::prop::CallSetPropProps(held, false, false, false, false) && ran;
        ran = ue_wrap::engine::SetActorEnableCollision(held, true) && ran;  // the display had turned it off
    } else {
        coop::prop_echo_suppress::MarkIncomingDestroy(held);
        ran = ue_wrap::engine::DestroyActor(held) && ran;
    }
    if (ran)
        UE_LOGI("kerfur_held: a copy let go of %s", mirror ? "a mirror" : "an object with no id, destroyed");
    else
        UE_LOGW("kerfur_held: a copy did not let go of %s whole", mirror ? "a mirror" : "an object with no id");
}

void Show(Held& h, void* copy, void* prop) {
    if (K::HeldObject(copy) != prop) Release(copy);
    ue_wrap::engine::SetAnimTickAlways(ue_wrap::anim::CharacterMesh(copy));  // from here on, one kerfur's cost
    h.prop.Set(prop);
    h.frames = kPosedFrames;
}

void PutInHand(const Held& h, void* copy, void* prop) {
    const uint32_t kerfurEid = h.kerfurEid, eid = h.wanted;
    // A join's position correction for this prop is older than the hand.
    coop::element::quiescence_drain::SupersedePosCorrection(eid, "kerfur held");
    const bool display = coop::hand_item::MakeDisplay(prop);
    K::PoseHands(copy);  // the object keeps its place from the pivot, which the host's tick had set before the take
    const bool shown = K::HoldShown(copy, prop);
    g_lastPutEid = eid;
    if (display && shown)
        UE_LOGI("kerfur_held: copy eid=%u holds prop eid=%u", kerfurEid, eid);
    else
        UE_LOGW("kerfur_held: copy eid=%u does not hold prop eid=%u as the game holds it (%s%s)", kerfurEid, eid,
                display ? "" : "physics or collision left on; ", shown ? "" : "a step of the hand did not run");
}

}  // namespace

void Want(void* copy, uint32_t kerfurEid, uint32_t propEid) {
    UE_ASSERT_GAME_THREAD("kerfur_held::Want");
    if (coop::dev::omega_red::HeldOff()) return;  // [dev] red `held`
    size_t i = IndexOf(copy);
    if (!propEid) {
        Release(copy);
        if (i < g_held.size()) g_held.erase(g_held.begin() + i);
        return;
    }
    if (i == g_held.size()) {
        g_held.emplace_back();
        g_held.back().copy.Set(copy);
    }
    g_held[i].kerfurEid = kerfurEid;
    g_held[i].wanted = propEid;
    g_held[i].frames = 0;
    // [dev] red `order`: the prop is not resolved here, so that the wait runs.
    const bool order = coop::dev::omega_red::BindHeldBack();
    void* const prop = order ? nullptr : coop::remote_prop::ResolveLiveActorByEid(propEid);
    if (prop) {
        UE_LOGI("kerfur_held: copy eid=%u is told of prop eid=%u -- the prop came first", kerfurEid, propEid);
        Show(g_held[i], copy, prop);
        return;
    }
    UE_LOGI("kerfur_held: copy eid=%u is told of prop eid=%u -- the look came first", kerfurEid, propEid);
    if (!order) return;
    const auto it = g_heldBack.find(propEid);
    if (it == g_heldBack.end()) return;
    void* const late = it->second.Get();
    g_heldBack.erase(it);
    if (!late) return;
    UE_LOGI("kerfur_held: prop eid=%u had bound before the look; its bind is told now", propEid);
    OnPropBound(propEid, late);
}

bool HoldsOrAwaits(void* copy) { return K::HeldObject(copy) || IndexOf(copy) < g_held.size(); }

void OnPropBound(uint32_t eid, void* actor) {
    coop::kerfur_command_take::OnPropBound(eid, actor);
    const bool order = coop::dev::omega_red::BindHeldBack();  // [dev]
    if (g_held.empty() && !order) return;
    bool wanted = false;
    for (Held& h : g_held) {
        if (h.wanted != eid) continue;
        void* const copy = h.copy.Get();
        if (!copy) continue;
        wanted = true;
        Show(h, copy, actor);
    }
    if (order && !wanted) g_heldBack[eid].Set(actor);
}

void End(void* copy) {
    UE_ASSERT_GAME_THREAD("kerfur_held::End");
    Release(copy);
    const size_t i = IndexOf(copy);
    if (i < g_held.size()) g_held.erase(g_held.begin() + i);
}

void Forget() {
    g_held.clear();
    g_heldBack.clear();
    g_lastPutEid = 0;
    coop::kerfur_command_take::Forget();  // the world's end ends a pending give
}

void Tick() {
    if (g_held.empty()) return;
    for (size_t i = 0; i < g_held.size();) {
        void* const copy = g_held[i].copy.Get();
        if (!copy) {
            g_held.erase(g_held.begin() + i);
            continue;
        }
        Held& h = g_held[i];
        if (h.frames && --h.frames == 0) {
            if (void* const prop = h.prop.Get()) PutInHand(h, copy, prop);
        } else if (K::HeldObject(copy)) {
            K::PoseHands(copy);
        }
        ++i;
    }
}

namespace dev {
uint32_t LastPutEid() { return g_lastPutEid; }
}  // namespace dev

}  // namespace coop::kerfur_held
