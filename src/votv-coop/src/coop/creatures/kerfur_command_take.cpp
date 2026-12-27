// coop/creatures/kerfur_command_take.cpp -- see coop/creatures/kerfur_command_take.h.

#include "coop/creatures/kerfur_command_take.h"

#include "coop/dev/omega_red.h"             // [dev] red `give`
#include "coop/element/intent_authority.h"  // the reach judge a client intent is held to
#include "coop/element/registry.h"          // LivePropActor
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/container_birth.h"     // Awaited: a thrown container's contents
#include "coop/props/container_reach.h"     // kReachUU: the arm length the use trace is cast with
#include "coop/props/hand_give.h"
#include "coop/props/host_spawn_watcher.h"  // CaptureBirths: the object the kerfur's drop makes
#include "coop/props/prop_drop_intent.h"    // DropWouldBeSuppressed
#include "coop/props/prop_hold.h"           // who holds or reserves a prop
#include "coop/props/prop_record_awaits.h"  // StillAwaited: a dropped prop's author record

#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_events.h"  // ReadIgnoreSave
#include "ue_wrap/actors/prop_flags.h"   // IsStatic
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"               // ActorReachSphere, TryGetActorLocation
#include "ue_wrap/engine/engine_mainplayer.h"    // the hand and the dropped item
#include "ue_wrap/engine/engine_player_verbs.h"  // simulateDrop

#include <cmath>

namespace coop::kerfur_command_take {
namespace {

namespace E   = ue_wrap::engine;
namespace K   = ue_wrap::kerfur;
namespace R   = ue_wrap::reflection;
namespace HSW = coop::host_spawn_watcher;
using KR = coop::net::kerfur_command_answer::KerfurRefusal;
using coop::element::ElementId;

// CLIENT: the one give this machine waits to send: the item was dropped and has no element id yet.
struct PendingGive {
    ue_wrap::CachedObjRef kerfur;
    ue_wrap::CachedObjRef item;
    uint32_t eid = 0;  // the item's, once bound
};
std::optional<PendingGive> g_give;

// Whether the prop's colliding bounds are within the arm's reach of the kerfur.
bool NearKerfur(void* kerfur, void* prop) {
    ue_wrap::FVector at{}, centre{};
    float radius = 0.f;
    if (!E::TryGetActorLocation(kerfur, at) || !E::ActorReachSphere(prop, centre, radius)) return false;
    const float dx = centre.X - at.X, dy = centre.Y - at.Y, dz = centre.Z - at.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz) - radius <= coop::props::container_reach::kReachUU;
}

// Whether a hand could have carried the prop here. The kerfur's take destroys the original, so a fixed piece, a part of
// another actor, or a trash pile must not reach it: an honest guest's item comes out of its own hand.
bool FitsAHand(void* prop) {
    namespace P = ue_wrap::prop;
    bool ignoreSave = false;
    return P::IsDescendantOfProp(prop) && !P::IsTrashActor(prop) && !P::IsTrashBitsPile(prop) && !P::IsStatic(prop) &&
           !E::IsChildActor(prop) && P::ReadIgnoreSave(prop, ignoreSave) && !ignoreSave;
}

// HOST: the kerfur takes `propEid` from the world, by the game's own take.
std::optional<KR> TakeFrom(coop::net::Session& session, void* kerfur, uint8_t slot, uint32_t propEid) {
    void* const prop = coop::element::LivePropActor(static_cast<ElementId>(propEid));
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(slot);
    void* const puppet = rp && rp->valid() ? rp->GetActor() : nullptr;
    const char* why = nullptr;
    if (!prop || !puppet) {
        why = "no live prop, or no body of the sender";
    } else if (K::HeldObject(kerfur)) {
        why = "the kerfur holds something";
    } else if (!coop::element::IntentTarget::ForClientIntent(session, slot, coop::props::container_reach::kReachUU)
                    .Authorize(prop)) {
        why = "the prop is out of the sender's reach";
    } else if (!NearKerfur(kerfur, prop)) {
        why = "the prop is out of the kerfur's reach";
    } else if (coop::prop_hold::HeldByOther(prop, slot) || coop::prop_hold::ReservedByOther(prop, 0)) {
        why = "another player holds the prop, or a take has reserved it";
    } else if (!FitsAHand(prop)) {
        why = "no hand carries that prop";
    } else if (!K::TakeObject(kerfur, puppet, prop)) {
        why = "the kerfur's own take did not leave it holding";
    }
    if (why) {
        UE_LOGI("kerfur_command_take: HOST refused prop eid=%u from slot %u -- %s", propEid,
                static_cast<unsigned>(slot), why);
        return KR::Unavailable;
    }
    UE_LOGI("kerfur_command_take: HOST took prop eid=%u from slot %u into the kerfur's hand", propEid,
            static_cast<unsigned>(slot));
    return std::nullopt;
}

// HOST: the kerfur drops what it holds, by its own drop, and the object that makes goes to `slot`'s hand. The game's
// take-back is not run: it writes the host's own inventory and save.
std::optional<KR> ReturnTo(void* kerfur, uint8_t slot) {
    void* const held = K::HeldObject(kerfur);
    if (!held) return std::nullopt;
    void* const cls = R::ClassOf(held);
    HSW::CaptureBirths(true);
    const bool dropped = K::DropHeld(kerfur);
    HSW::CaptureBirths(false);
    void* prop = nullptr;
    for (const auto& born : HSW::CapturedBirths()) {
        void* const actor = born.Get();
        if (actor && R::ClassOf(actor) == cls) {
            prop = actor;
            break;
        }
    }
    if (!dropped || !prop) {
        UE_LOGW("kerfur_command_take: HOST could not hand slot %u what the kerfur holds -- %s",
                static_cast<unsigned>(slot), dropped ? "no object of its class was made" : "its drop did not run");
        return KR::Unavailable;
    }
    if (!coop::dev::omega_red::GiveOff())  // [dev] red `give`
        coop::hand_give::Give(slot, prop, coop::hand_give::Into::Hand);
    UE_LOGI("kerfur_command_take: HOST dropped what the kerfur held for slot %u", static_cast<unsigned>(slot));
    return std::nullopt;
}

}  // namespace

Press ClientPress(void* kerfur, bool holds) {
    UE_ASSERT_GAME_THREAD("kerfur_command_take::ClientPress");
    if (holds) return Press::Return;
    void* const player = coop::players::Registry::Get().Local();
    E::MainPlayerGrabState hands{};
    if (!player || !E::ReadMainPlayerGrabState(player, hands)) return Press::Unavailable;
    // An empty hand and an empty kerfur: nothing, as in the game; an earlier give still waits for its item's id.
    if (!hands.holdingActor) return Press::Nothing;
    if (coop::prop_drop_intent::DropWouldBeSuppressed()) return Press::Unavailable;
    const bool ran = E::InvokeMainPlayerSimulateDrop(player, /*dontWakeup=*/false, /*place=*/true,
                                                     /*dontCollect=*/true);
    void* const item = E::ReadMainPlayerDroppedItem(player);
    E::MainPlayerGrabState after{};
    if (!ran || !item || !R::IsLive(item) || !E::ReadMainPlayerGrabState(player, after) || after.holdingActor) {
        UE_LOGW("kerfur_command_take: the hand's item was not dropped for the kerfur");
        return Press::Unavailable;
    }
    if (g_give) UE_LOGI("kerfur_command_take: an earlier give, whose item has no element id yet, is dropped");
    g_give.emplace();
    g_give->kerfur.Set(kerfur);
    g_give->item.Set(item);
    UE_LOGI("kerfur_command_take: dropped the hand's item for the kerfur, the give waits for its element id");
    return Press::Nothing;
}

void OnPropBound(uint32_t eid, void* actor) {
    if (g_give && g_give->item.Is(actor)) g_give->eid = eid;
}

std::optional<Give> TakeReady() {
    if (!g_give) return std::nullopt;
    void* const kerfur = g_give->kerfur.Get();
    const bool itemLives = g_give->item.Get() != nullptr;
    if (!kerfur || !itemLives) {
        g_give.reset();
        return std::nullopt;
    }
    if (!g_give->eid) return std::nullopt;
    const Give out{kerfur, g_give->eid};
    g_give.reset();
    return out;
}

bool StillAwaited(uint32_t propEid) {
    void* const prop = coop::element::LivePropActor(static_cast<ElementId>(propEid));
    if (!prop) return false;
    return coop::prop_record_awaits::StillAwaited(ue_wrap::prop::GetInteractableKeyString(prop)) ||
           coop::props::container_birth::Awaited(prop, 0);
}

std::optional<KR> HostRun(coop::net::Session& session, void* kerfur, uint8_t slot, uint32_t propEid) {
    UE_ASSERT_GAME_THREAD("kerfur_command_take::HostRun");
    return propEid ? TakeFrom(session, kerfur, slot, propEid) : ReturnTo(kerfur, slot);
}

void Forget() { g_give.reset(); }

}  // namespace coop::kerfur_command_take
