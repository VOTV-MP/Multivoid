// coop/building/building_enrol.cpp -- see coop/building/building_enrol.h.

#include "coop/building/building_enrol.h"

#include "coop/building/building_lifecycle.h"
#include "coop/dev/building_join_drill.h"
#include "coop/element/building.h"
#include "coop/element/mirror_managers.h"  // BuildingMirrors
#include "coop/element/registry.h"
#include "coop/net/session_config.h"
#include "coop/props/prop_element_tracker.h"  // EnsureUniqueKey: the host's key authority
#include "ue_wrap/actors/prop.h"              // IsClassBuildPiece, GetInteractableKeyString
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"  // IsChildActor
#include "ue_wrap/engine/world_identity.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace coop::building_enrol {
namespace {

namespace R   = ue_wrap::reflection;
namespace OI  = ue_wrap::object_index;
namespace WI  = ue_wrap::world_identity;
namespace BJD = coop::dev::building_join_drill;

// WireKey::data, which names a piece on the wire.
constexpr size_t kMaxKeyChars = 31;

std::string Narrow(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) s.push_back(static_cast<char>(c & 0xFF));
    return s;
}

struct WalkCtx {
    PieceFn fn;
    void*   ctx;
    void*   world;  // the world the pieces must belong to; null when it cannot be read (the world term fails open)
};

void OnInstance(void* c, void* obj, int32_t) {
    auto* w = static_cast<WalkCtx*>(c);
    if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
    if (w->world && WI::WorldOf(obj) != w->world) return;  // a dying world's piece is not this world's
    // A child actor carries no cross-peer identity, and the key index never reads one: a row or an op for it could not be
    // answered by a joiner, so the walk does not meet it.
    if (ue_wrap::engine::IsChildActor(obj)) return;
    w->fn(w->ctx, obj, R::ClassOf(obj));
}

struct Candidate {
    void* actor;
};

void Collect(void* ctx, void* actor, void*) { static_cast<std::vector<Candidate>*>(ctx)->push_back({actor}); }

// What enrolling one piece came to.
enum class Enrolled : uint8_t { Made, Already, Unnamed, Failed };

// One piece's row: the key it carries, made unique when another live actor holds it (the host is the key authority), the
// row typed by its class, and the key the piece was found with kept when it was re-keyed. `eid` is the row's id when the
// result is Made or Already. A re-key runs a Blueprint body, so a walk's callback never calls this.
Enrolled EnrolOne(void* actor, coop::element::ElementId& eid, bool& rekeyed) {
    rekeyed = false;
    eid = coop::element::Registry::Get().EidForActor(actor);
    if (eid != coop::element::kInvalidId) return Enrolled::Already;
    const std::wstring cls = R::ClassNameOf(actor);
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(actor);
    if (!coop::building_enrol::WireableKey(key)) return Enrolled::Unnamed;
    const std::wstring enrolKey = coop::prop_element_tracker::EnsureUniqueKey(actor, key, cls, /*contentSource=*/true);
    if (!coop::building_enrol::WireableKey(enrolKey)) return Enrolled::Unnamed;
    auto row = std::make_unique<coop::element::Building>();
    row->SetName(Narrow(enrolKey));
    row->SetTypeName(Narrow(cls));
    if (enrolKey != key) {
        row->SetOrigKey(Narrow(key));
        rekeyed = true;
    }
    row->SetActor(actor, R::InternalIndexOf(actor));
    eid = coop::element::BuildingMirrors().AllocAndInstall(std::move(row), /*isHost=*/true);
    if (eid == coop::element::kInvalidId) {
        UE_LOGW("building_enrol: no element id for '%ls' key='%ls' (the registry's host range is full?)", cls.c_str(),
                enrolKey.c_str());
        return Enrolled::Failed;
    }
    return Enrolled::Made;
}

}  // namespace

bool WireableKey(const std::wstring& key) {
    if (key.empty() || key == L"None" || key.size() > kMaxKeyChars) return false;
    for (wchar_t c : key)
        if (c < 0x20 || c > 0x7E) return false;
    return true;
}

bool WalkLivePieces(PieceFn fn, void* ctx) {
    if (!fn || !ue_wrap::game_thread::IsGameThread()) return false;
    void* const world = WI::CurrentWorld();
    if (!world && !WI::Degraded()) return false;  // across a travel: a walk now would be of nothing, or of the dying world
    WalkCtx w{fn, ctx, world};
    // The object index lists each class's instances, so the walk reads the few classes that are pieces; while it trails
    // the engine its membership is not the array's, and the array is walked (world_load_episode's census does the same).
    if (OI::IsSeeded() && OI::Backlog() == 0) {
        OI::ForEachClass(
            [](void* c, void* cls, void*) {
                if (ue_wrap::prop::IsClassBuildPiece(cls)) OI::ForEachInstance(cls, &OnInstance, c);
            },
            &w);
        return true;
    }
    const int32_t n = R::NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = R::ObjectAt(i);
        if (!obj || !ue_wrap::prop::IsClassBuildPiece(R::ClassOf(obj))) continue;
        OnInstance(&w, obj, i);
    }
    return true;
}

coop::element::ElementId EnrolPiece(void* actor) {
    if (!actor || !R::IsLive(actor) || !coop::building_lifecycle::ActiveSession(coop::net::Role::Host))
        return coop::element::kInvalidId;
    coop::element::ElementId eid = coop::element::kInvalidId;
    bool rekeyed = false;
    EnrolOne(actor, eid, rekeyed);  // Unnamed and Failed leave `eid` invalid
    return eid;
}

int EnrolLivePieces() {
    if (!coop::building_lifecycle::ActiveSession(coop::net::Role::Host)) return 0;
    if (BJD::CurrentArm() == BJD::Arm::EnrolOff) {  // [dev] the join drill's red
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("building_enrol: [dev] building_join_drill=enrol_off -- no row is made");
        }
        return 0;
    }
    // The walk first, the rows after: a re-key runs a Blueprint body, which a walk's callback must not.
    std::vector<Candidate> found;
    if (!WalkLivePieces(&Collect, &found)) {
        UE_LOGW("building_enrol: the world could not be walked for building pieces now -- no row was made this time");
        return 0;
    }
    int made = 0, rekeyed = 0, already = 0, unnamed = 0, failed = 0;
    for (const Candidate& c : found) {
        void* actor = c.actor;
        if (!R::IsLive(actor)) continue;
        coop::element::ElementId eid = coop::element::kInvalidId;
        bool wasRekeyed = false;
        switch (EnrolOne(actor, eid, wasRekeyed)) {
        case Enrolled::Made:    ++made; break;
        case Enrolled::Already: ++already; break;
        case Enrolled::Unnamed: ++unnamed; break;
        case Enrolled::Failed:  ++failed; break;
        }
        if (wasRekeyed) ++rekeyed;
    }
    UE_LOGI("building_enrol: %d piece row(s) made (%d re-keyed), %d already held one, %d with no usable key, %d failed, "
            "of %zu live piece(s)",
            made, rekeyed, already, unnamed, failed, found.size());
    return made;
}

}  // namespace coop::building_enrol
