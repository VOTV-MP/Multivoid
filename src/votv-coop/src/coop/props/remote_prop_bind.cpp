// coop/props/remote_prop_bind.cpp -- the wire mirrors' identity: an eid bound to its copy, with what waited for the bind, and
// the reads from an eid to its actor and back. The PropPose tick and the releases are remote_prop.cpp's.

#include "coop/props/remote_prop.h"
#include "remote_prop_internal.h"  // impl-private (src-local), NOT under include/

#include "coop/config/config.h"           // ResolveEnum, for the hostile drill's red
#include "coop/config/config_registry.h"  // the hostile drill row
#include "coop/element/element.h"
#include "coop/element/mirror_manager.h"
#include "coop/element/mirror_managers.h"  // PropMirrors
#include "coop/element/prop.h"
#include "coop/element/registry.h"
#include "coop/building/roll_bound.h"   // OnBound: a guest's dropped roll waits for its id before the lay is asked
#include "coop/interactables/atv_drill_events.h"    // NoteMirrorBound: the ATV drill's arrival event
#include "coop/interactables/physmods_ask.h"        // OnBound: a module let go at a slot is asked at its bind
#include "coop/element/bind_wait.h"  // OnBound / MarkDeferred: the bind funnel releases and marks
#include "coop/player/chair_seat.h"
#include "coop/props/container_act_host.h"  // overlap::OnBound: an overlap put waits for a prop's bind
#include "coop/props/pile_look.h"
#include "coop/creatures/family_prop.h"  // Bound: a creature on the prop lanes gets its copy's set-up at its bind
#include "coop/creatures/kerfur_held.h"  // OnPropBound: a kerfur copy waits for the prop it holds
#include "coop/creatures/walker_state_client.h"  // OnBound: a walker copy bound after the host sent its state takes the state here
#include "coop/props/prop_act_state.h"  // Retry: a state family copy bound after the host sent its state
#include "coop/props/roomba_sync.h"  // OnBound: a cleaner copy bound after the host sent its state takes the state here
#include "coop/props/miner_sync.h"  // OnBound: a mining rig copy bound after the host sent its state takes the state here
#include "coop/props/bucket_sync.h"  // OnBound: a bucket or bag copy bound after the host sent its row takes the row here
#include "coop/props/dingus_sync.h"  // OnBound: a dingus copy bound under a found key is marked found
#include "coop/world/bury/bury_client.h"  // OnPropBound: a grab mound waits for its prop's copy
#include "coop/element/identity_create.h"  // CreateOrAdoptPropMirror, the prop-mirror bind
#include "coop/interactables/drive_payload_sync.h"

#include <string>
#include <vector>

#include "ue_wrap/engine/engine.h"  // SetActorLifeSpan

namespace coop::remote_prop {

using coop::element::PropMirrors;   // canonical accessor (coop/element/mirror_managers.h)

// The named bind entry (OnSpawn, OnConvert, the kerfur materialise); it forwards to
// CreateOrAdoptPropMirror, the one collision-reconciling create path. A re-bind of the same
// (eid, actor) is a no-op; rebindInPlace is the morph.
void RegisterPropMirror(coop::element::ElementId eid,
                        void* actor,
                        const std::wstring& key,
                        const std::wstring& cls,
                        int senderSlot,
                        bool rebindInPlace) {
    coop::element::CreateOrAdoptPropMirror(eid, actor, key, cls, senderSlot, rebindInPlace);
    // A pile bound after its look arrived takes the look here (coop/props/pile_look.h) -- when the
    // bind took: the create path can refuse one (a steal across rows, a 1:1 conflict, the host
    // authority wall), and then `actor` is not this eid's and must not wear its look.
    auto* row = coop::element::Registry::Get().Get(eid);
    if (row && row->HoldsLive(actor)) {
        coop::pile_look::OnBound(static_cast<uint32_t>(eid), actor);
        coop::roll_bound::OnBound(static_cast<uint32_t>(eid), actor);  // a guest's lay under way learns its dropped roll's id
        coop::drive_payload_sync::OnBound(static_cast<uint32_t>(eid), actor, senderSlot);  // a data drive's row, by its author
        // A burst's burning debris gives itself its life at its begin play, by a fuel the burst rolled and no peer else has: the host
        // ends it for all.
        if (cls == L"burningDebris_C") ue_wrap::engine::SetActorLifeSpan(actor, 0.f);
        coop::family_prop::Bound(eid, actor);  // the brain-off copy's set-up; no-op for every other prop
        coop::walker_state_client::OnBound(actor, key);  // a walker copy takes the host's held pose and hunt
        coop::dingus_sync::OnBound(actor, key);  // a dingus copy under a found key goes quiet at its bind, on every role
        coop::prop_act_state::Retry(actor, static_cast<uint32_t>(eid));  // a state family copy takes the state held for it
        coop::roomba_sync::OnBound(static_cast<uint32_t>(eid), actor, cls.c_str());  // a cleaner copy takes its held state
        coop::miner_sync::OnBound(static_cast<uint32_t>(eid), actor);  // a mining rig copy takes the state sent before it
        coop::chair_seat::OnBound(static_cast<uint32_t>(eid));  // a chair copy takes the players the host said sit on it
        coop::physmods_ask::OnBound(static_cast<uint32_t>(eid), actor);  // a module let go at a module slot is asked now
        coop::bucket_sync::OnBound(static_cast<uint32_t>(eid), actor);  // a bucket or bag copy takes the row sent before it
        coop::bury_client::OnPropBound(static_cast<uint32_t>(eid), actor);  // a grab mound parked for this prop buries it, once
        coop::kerfur_held::OnPropBound(static_cast<uint32_t>(eid), actor);  // a kerfur copy that waits for it holds it
        coop::element::bind_wait::OnBound(static_cast<uint32_t>(eid));  // messages held for this eid replay at the next Pump
        coop::props::container_act_host::overlap::OnBound(actor);  // an overlap put that waited for this id
        coop::atv_drill_events::NoteMirrorBound(cls, actor);  // [dev] the ATV drill's battery; one compare when off
    } else if (!row && actor && eid != 0 && eid != coop::element::kInvalidId) {
        // Refused and rowless: no retry runs inside the create path, so messages for the eid wait here until a
        // later bind, a destroy of it, or the world change.
        coop::element::bind_wait::MarkDeferred(static_cast<uint32_t>(eid), "the create path refused the bind");
    }
}

// The eid bound to `actor` among the Prop elements: the mirror-side fallback the chipPile grab
// hook uses when a client grabs a host-owned pile, whose mirror is not in the forward map. O(n):
// a snapshot under the manager lock, then a lock-free walk that reads GetActor and GetId only. For
// the grab edge and the spawn receiver's steal gate; a caller that runs per swing or per candidate
// asks Registry::EidForActor, which is O(1).
coop::element::ElementId ResolveMirrorEidByActor(void* actor, bool wireMirrorOnly) {
    if (!actor) return coop::element::kInvalidId;
    std::vector<coop::element::Prop*> snap;
    PropMirrors().Snapshot(snap);
    for (coop::element::Prop* p : snap) {
        if (!p || p->GetActor() != actor) continue;
        // wireMirrorOnly skips the local rows: an actor can carry a local row and a wire row, and
        // the unordered walk picked either.
        if (wireMirrorOnly && !p->IsMirror()) continue;
        return p->GetId();
    }
    return coop::element::kInvalidId;
}

namespace {
// The hostile drill's red `eid_type_off`: an eid resolves to its actor whatever the element's
// type, the read this function had before it named the Prop type. Off in every other run.
bool EidTypeCheckOff_() {
    static const bool s = coop::config::ResolveEnum(coop::config_registry::rows::hostile_drill) == "eid_type_off";
    return s;
}
}  // namespace

// A Prop element id to its live actor, or null; the clump is identified this way, its key never
// sticks. An eid of any other element type (an NPC, a player) names no prop and resolves to null.
// Shared with the destroy TU.
void* ResolveLiveActorByEid(uint32_t eid) {
    if (eid == 0 || eid == coop::element::kInvalidId) return nullptr;
    if (!EidTypeCheckOff_()) return coop::element::LivePropActor(eid);
    coop::element::Element* e = coop::element::Registry::Get().Get(eid);
    if (!e) return nullptr;
    void* actor = e->GetActor();
    // IsLiveAt, not IsLive: the actor is engine-owned and unrooted, so a GC pass since the
    // pose was queued may have freed it; only the cached GUObjectArray slot is read.
    return (actor && e->HoldsLive(actor)) ? actor : nullptr;
}

}  // namespace coop::remote_prop
