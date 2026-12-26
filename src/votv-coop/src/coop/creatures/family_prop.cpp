// coop/creatures/family_prop.cpp -- see coop/creatures/family_prop.h.

#include "coop/creatures/family_prop.h"

#include "coop/creatures/npc_mirror_brain.h"
#include "npc_mirror_families.h"  // src-local: ParkMirror, the install's park by the class's row
#include "coop/dev/murderfur_red.h"
#include "coop/element/death_seam.h"
#include "coop/element/mirror_managers.h"  // NpcMirrors
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/world/creature_event_relay.h"

#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <vector>

namespace coop::family_prop {
namespace {

namespace R  = ue_wrap::reflection;
namespace EL = coop::element;
namespace B  = coop::npc_mirror_brain;
namespace P  = ue_wrap::profile;
namespace RED = coop::dev::murderfur_red;

coop::net::Session* g_session = nullptr;
CopyListener g_copyBound = nullptr;
CopyListener g_copyEnded = nullptr;
SpawnSentFn g_spawnSent = nullptr;

// The copies bound this session, so a body is set up once and its end names its id. The element is gone before the
// actor when the host's destroy arrives, so the end is heard by the class.
struct Record {
    EL::ElementId eid;
    int32_t index;
    int32_t serial;
};
std::vector<Record> g_records;
bool g_endSubscribed = false;

bool HasRole(coop::net::Role role) { return g_session && g_session->role() == role; }

bool ParkedClass(void* actor) { return actor && B::IsParkedClass(R::ClassOf(actor)); }

// The copy's end, after the engine's own: the mark goes, of a body that was never bound or was replaced too, and what
// was held for it.
void OnEnd(const EL::death_seam::ActorEnd& end) {
    B::UnmarkMirror(end.actorIndex, end.actorSerial);
    for (auto it = g_records.begin(); it != g_records.end(); ++it) {
        if (it->index != end.actorIndex || it->serial != end.actorSerial) continue;
        const EL::ElementId eid = it->eid;
        g_records.erase(it);
        if (g_copyEnded) g_copyEnded(eid);
        return;
    }
}

}  // namespace

void Install(coop::net::Session* session) { g_session = session; }

void OnDisconnect() { g_records.clear(); }

void SetCopyListeners(CopyListener bound, CopyListener ended) {
    g_copyBound = bound;
    g_copyEnded = ended;
}

void SetSpawnSentListener(SpawnSentFn fn) { g_spawnSent = fn; }

void BeforeFinish(void* actor) {
    if (!HasRole(coop::net::Role::Client) || !ParkedClass(actor)) return;
    B::PrepareBirth(actor);
}

void Bound(EL::ElementId eid, void* actor) {
    if (!HasRole(coop::net::Role::Client) || !actor || !R::IsLive(actor) || !ParkedClass(actor)) return;
    if (RED::Is(RED::Red::Bind)) return;
    const int32_t index = R::InternalIndexOf(actor);
    const int32_t serial = R::AllocateSlotSerial(index);
    Record* held = nullptr;
    bool known = false;  // this body was set up under another id: only what is told by the id follows
    for (Record& r : g_records) {
        if (r.eid == eid) held = &r;
        else if (r.index == index && r.serial == serial) known = true;
    }
    if (held && held->index == index && held->serial == serial) return;
    if (!g_endSubscribed) {
        // The class is loaded now that a body of it stands.
        g_endSubscribed = EL::death_seam::SubscribeClass(P::name::PropClass_MurderKerfur, &OnEnd);
        if (!g_endSubscribed) UE_LOGW("family_prop: a copy's end will not be heard -- the class did not resolve");
    }
    if (held) *held = Record{eid, index, serial};
    else g_records.push_back(Record{eid, index, serial});
    // Marked already means it was spawned here and its BeginPlay refused; a twin the client's own save loaded ran whole.
    const bool adopted = !B::IsMarkedMirror(actor);
    if (adopted) B::PrepareBirth(actor);
    const bool counted = coop::creature_event_relay::OnMirrorBound(eid, actor);
    if (!known) {
        B::SetUpPresentation(actor, adopted ? B::Origin::Adopted : B::Origin::Spawned);
        B::ParkMirror(actor, eid);
    }
    // The relay took a twin's own setEvent(true) back, and at its destroy the element is gone before the actor, so its own
    // false would count down twice. One the relay could not bind keeps its own pair.
    if (adopted && counted) ue_wrap::field_io::WriteBoolProperty(actor, L"inEvent", false);
    UE_LOGI("family_prop: %ls copy bound eid=%u (%s)", R::ClassNameOf(actor).c_str(), eid,
            adopted ? "adopted" : "spawned");
    if (g_copyBound) g_copyBound(eid);
}

void* CopyOf(EL::ElementId eid) {
    if (EL::Npc* const npc = EL::NpcMirrors().Get(eid)) return npc->IsMirror() ? npc->LiveActor() : nullptr;
    const EL::Element* const el = EL::Registry::Get().Get(eid);
    if (!el || el->GetType() != EL::ElementType::Prop || !el->IsMirror()) return nullptr;
    void* const actor = el->LiveActor();
    return actor && B::IsMarkedMirror(actor) ? actor : nullptr;
}

EL::ElementId HostEidOf(void* actor) {
    if (!actor) return EL::kInvalidId;
    const EL::Registry& reg = EL::Registry::Get();
    const EL::ElementId eid = reg.EidForActor(actor);
    const EL::Element* const el = eid == EL::kInvalidId ? nullptr : reg.Get(eid);
    return el && el->GetType() == EL::ElementType::Prop && !el->IsMirror() && B::CarriesFamily(*el) ? eid
                                                                                                   : EL::kInvalidId;
}

void* HostActorOf(EL::ElementId eid) {
    const EL::Element* const el = EL::Registry::Get().Get(eid);
    if (!el || el->GetType() != EL::ElementType::Prop || el->IsMirror() || !B::CarriesFamily(*el)) return nullptr;
    return el->LiveActor();
}

void Announced(EL::ElementId eid, void* actor, bool sent, int slot) {
    if (!HasRole(coop::net::Role::Host) || eid == 0 || eid == EL::kInvalidId || !ParkedClass(actor)) return;
    coop::creature_event_relay::OnNpcEnrolled(eid, actor);
    if (g_spawnSent) g_spawnSent(eid, actor, "", 0, sent, slot);
}

void AnnounceToSlot(int slot) {
    if (!HasRole(coop::net::Role::Host)) return;
    std::vector<EL::Registry::ActorIdPair> props;
    EL::Registry::Get().SnapshotActorsByType(EL::ElementType::Prop, props);
    for (const auto& p : props) {
        if (p.mirror || !p.actor || !R::IsLiveByIndex(p.actor, p.internalIdx)) continue;
        Announced(p.id, p.actor, /*sent=*/true, slot);
    }
}

}  // namespace coop::family_prop
