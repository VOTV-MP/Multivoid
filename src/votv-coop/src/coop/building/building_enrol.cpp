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
    // Every caller decides a miss from the walk (a joiner's copy lacking, a key no piece holds), so the index first
    // takes every birth the engine announced: a piece spawned earlier in this frame is still in the listener queue,
    // where Backlog() cannot see it (object_index.h, DrainAll).
    if (OI::IsSeeded() && OI::DrainAll() != SIZE_MAX && OI::Backlog() == 0) {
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
    const coop::element::ElementId held = coop::element::Registry::Get().EidForActor(actor);
    if (held != coop::element::kInvalidId) return held;
    const std::wstring cls = R::ClassNameOf(actor);
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(actor);
    if (!WireableKey(key)) return coop::element::kInvalidId;
    const std::wstring enrolKey = coop::prop_element_tracker::EnsureUniqueKey(actor, key, cls, /*contentSource=*/true);
    if (!WireableKey(enrolKey)) return coop::element::kInvalidId;
    auto row = std::make_unique<coop::element::Building>();
    row->SetName(Narrow(enrolKey));
    row->SetTypeName(Narrow(cls));
    if (enrolKey != key) row->SetOrigKey(Narrow(key));
    row->SetActor(actor, R::InternalIndexOf(actor));
    const coop::element::ElementId eid = coop::element::BuildingMirrors().AllocAndInstall(std::move(row), /*isHost=*/true);
    if (eid == coop::element::kInvalidId)
        UE_LOGW("building_enrol: no element id for '%ls' key='%ls' (the registry's host range is full?)", cls.c_str(),
                enrolKey.c_str());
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
    int made = 0, rekeyed = 0, already = 0, unmade = 0;
    for (const Candidate& c : found) {
        void* actor = c.actor;
        if (!R::IsLive(actor)) continue;
        if (coop::element::Registry::Get().EidForActor(actor) != coop::element::kInvalidId) {
            ++already;
            continue;
        }
        const coop::element::ElementId eid = EnrolPiece(actor);
        if (eid == coop::element::kInvalidId) {
            ++unmade;
            continue;
        }
        ++made;
        const coop::element::Building* row = coop::element::BuildingMirrors().Get(eid);
        if (row && !row->OrigKey().empty()) ++rekeyed;
    }
    UE_LOGI("building_enrol: %d piece row(s) made (%d re-keyed), %d already held one, %d got none (no usable key, or no "
            "element id left), of %zu live piece(s)",
            made, rekeyed, already, unmade, found.size());
    return made;
}

}  // namespace coop::building_enrol
