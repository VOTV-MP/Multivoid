// coop/props/printed_object_swap.cpp -- what a client's copy of a printed object shows, and its changes: a box of the
// host's bounds, or the model of this player's own folder or of the host's file written out (coop/printer_model's
// standing of the model). A box turns into the model on the same actor, so a hand keeps it; any other change makes the
// copy anew from its kept state once nobody holds it. An actor runs the game's load once. A load that builds nothing
// leaves a box, and that model is not tried again this session. A client's alone: the host keeps no copy. Game thread.

#include "coop/element/identity_create.h"
#include "coop/player/players_registry.h"
#include "coop/printer_model/printer_model.h"
#include "coop/props/printer_models.h"
#include "printer_internal.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/asset_folder_scope.h"
#include "ue_wrap/devices/printed_model.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_procmesh.h"
#include "ue_wrap/engine/world_identity.h"

#include <filesystem>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace coop::printer_sync {
using namespace detail;

namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace PM = coop::printer_models;
namespace PW = coop::printer_model;
namespace PD = ue_wrap::printed_model;
namespace AF = ue_wrap::asset_folder_scope;
namespace fs = std::filesystem;
using ue_wrap::FRotator;
using ue_wrap::FVector;

enum class Shown : uint8_t { Box, Own, Host };

struct Copy {
    N::PrintedStatePayload state{};  // the host's latest: what a copy made anew is built from
    std::wstring name;
    ue_wrap::CachedObjRef actor;
    Shown shown = Shown::Box;
    fs::path root;                   // Shown::Host: the asset folder it was loaded from
    bool ran = false;                // this actor's one load has run
};
struct Want {
    Shown shown = Shown::Box;
    fs::path root;
};
struct Pose {
    FVector at{}, lin{}, ang{};
    FRotator rot{};
    bool read = false;
};

std::unordered_map<uint32_t, Copy> g_copies;  // by element id
std::set<uint32_t> g_queue;                   // the copies to look at again (an insert moves no iterator)
std::unordered_set<uint64_t> g_refused;       // the models whose load failed this session
uint64_t g_boxes = 0, g_models = 0;
bool g_worldListening = false;

void OnWorldReplaced() noexcept {
    g_copies.clear();
    g_queue.clear();
}

Want WantOf(const Copy& c) {
    const PW::Standing s = PW::StandingOf(c.state.hash, c.name);
    if (s.where == PW::Standing::Where::Box || g_refused.count(c.state.hash)) return {};
    if (s.where == PW::Standing::Where::Own) return {Shown::Own, {}};
    return {Shown::Host, s.root};
}

Pose ReadPose(void* actor) {
    Pose p;
    p.read = E::TryGetActorLocation(actor, p.at) && E::TryGetActorRotation(actor, p.rot);
    E::GetActorRootPhysicsVelocity(actor, p.lin, p.ang);
    return p;
}

void WritePose(void* actor, const Pose& p) {
    if (!p.read) return;
    E::SetActorLocation(actor, p.at);
    E::SetActorRotation(actor, p.rot);
    E::SetActorRootPhysicsVelocity(actor, p.lin, p.ang);
}

// The object of a model this player does not hold as the host does: a box of the host's bounds on its procedural mesh,
// physics on as a model's. False when no box was made.
bool MakeStandIn(void* actor, const N::PrintedStatePayload& p) {
    void* const mesh = Get<void*>(actor, L"ProceduralMesh", nullptr);
    const FVector centre{static_cast<float>(p.centre[0]), static_cast<float>(p.centre[1]), static_cast<float>(p.centre[2])};
    const FVector half{static_cast<float>(p.half[0]), static_cast<float>(p.half[1]), static_cast<float>(p.half[2])};
    if (!mesh || !BuildStandIn(mesh, centre, half, true, ue_wrap::FLinearColor{0.35f, 0.35f, 0.35f, 1.f}, nullptr))
        return false;
    E::SetComponentSimulatePhysics(mesh, true);
    return true;
}

// The game's load of `w` on an actor that has not loaded, with its properties.cfg. The host's file is read with its
// folder as the asset folder. True when the model stands.
bool LoadModel(void* actor, Copy& c, const Want& w) {
    bool ran = false;
    if (w.shown == Shown::Host) {
        fs::path root = w.root;
        root.make_preferred();
        AF::Scope scope(root.wstring());
        if (!scope.Active()) return false;
        Ours ours;
        ran = PD::Load(actor, true);
    } else {
        Ours ours;
        ran = PD::Load(actor, true);
    }
    c.ran = true;
    return ran && R::IsLive(actor) && Get<uint8_t>(actor, L"loaded", 0) != 0;
}

// The host's light and bites on a copy just built.
void Dress(void* actor, const Copy& c) {
    Put<int32_t>(actor, L"bites", c.state.bites);
    Put<uint8_t>(actor, L"lightActive", c.state.light);
    if (Get<uint8_t>(actor, L"loaded", 0)) CallNoArgs(actor, L"updLight");
}

// A copy made anew in `old`'s place and bound to its element, nothing built yet. `old` goes (the game may have taken it
// already). Null when the spawn failed, `old` left as it was.
void* MakeAnew(uint32_t eid, Copy& c, void* old, const Pose& pose) {
    N::PrintedStatePayload p = c.state;
    if (pose.read) {
        p.loc[0] = pose.at.X; p.loc[1] = pose.at.Y; p.loc[2] = pose.at.Z;
        p.rot[0] = pose.rot.Pitch; p.rot[1] = pose.rot.Yaw; p.rot[2] = pose.rot.Roll;
    }
    void* const fresh = SpawnCopy(p, TextOf(p.key, p.keyLen, N::kPrintKeyMax), c.name);
    if (!fresh) {
        UE_LOGW("printer_sync: printed eid=%u could not be made anew -- it stays as it is", eid);
        return nullptr;
    }
    // MTA's re-create keeps the element and its motion (CClientVehicle.cpp:3014-3016).
    coop::element::CreateOrAdoptPropMirror(static_cast<coop::element::ElementId>(eid), fresh, L"",
                                           R::ClassNameOf(fresh), 0, true);
    if (R::IsLive(old)) E::DestroyActor(old);
    c.actor.Set(fresh);
    c.ran = false;
    c.shown = Shown::Box;
    c.root.clear();
    return fresh;
}

// Puts `w` on an actor whose load has not run and whose mesh is empty, and returns the actor that shows it: another
// one when the game destroyed this one for a failed load.
void* Raise(uint32_t eid, Copy& c, void* actor, const Want& w, const Pose& pose) {
    bool model = false;
    if (w.shown != Shown::Box) {
        model = LoadModel(actor, c, w);
        if (!model) {
            g_refused.insert(c.state.hash);
            UE_LOGW("printer_sync: the load of '%ls' for printed eid=%u built nothing -- a box, and the model is not "
                    "tried again this session", c.name.c_str(), eid);
            if (!R::IsLive(actor) && !(actor = MakeAnew(eid, c, actor, pose))) return nullptr;
        }
    }
    bool built = model;
    if (model) {
        c.shown = w.shown;
        c.root = w.root;
        ++g_models;
        if (void* const mesh = PD::Mesh(actor)) E::SetComponentSimulatePhysics(mesh, true);
    } else {
        c.shown = Shown::Box;
        c.root.clear();
        built = MakeStandIn(actor, c.state);
        ++g_boxes;
    }
    Dress(actor, c);
    WritePose(actor, pose);
    UE_LOGI("printer_sync: printed eid=%u '%ls' shows %s (hash %016llx)", eid, c.name.c_str(),
            !built                  ? "nothing built"
            : c.shown == Shown::Own  ? "this player's own model"
            : c.shown == Shown::Host ? "the host's file"
                                     : "a box of the host's bounds",
            static_cast<unsigned long long>(c.state.hash));
    return actor;
}

// The change of a copy to `w`: a box takes the model on its own actor, anything else is made anew.
void Change(uint32_t eid, Copy& c, void* actor, const Want& w) {
    const Pose pose = ReadPose(actor);
    if (c.ran || w.shown == Shown::Box) {
        if (!(actor = MakeAnew(eid, c, actor, pose))) return;
    } else {
        ue_wrap::engine::procmesh::Clear(PD::Mesh(actor));  // the box and its hull
    }
    Raise(eid, c, actor, w, pose);
}

}  // namespace

namespace detail {

void* ShowCopy(void* actor, const N::PrintedStatePayload& p, const std::wstring& name) {
    if (!g_worldListening) g_worldListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldReplaced);
    g_queue.erase(p.eid);
    Copy& c = g_copies[p.eid];
    c = Copy{};
    c.state = p;
    c.name = name;
    c.actor.Set(actor);
    const Want w = WantOf(c);
    if (Get<uint8_t>(actor, L"loaded", 0)) {  // an actor that has run its load never runs it again
        c.ran = true;
        c.shown = w.shown;
        c.root = w.root;
        return actor;
    }
    return Raise(p.eid, c, actor, w, Pose{});
}

void KeepCopyState(const N::PrintedStatePayload& p, const std::wstring& name) {
    const auto it = g_copies.find(p.eid);
    if (it == g_copies.end()) return;
    Copy& c = it->second;
    const bool other = c.state.hash != p.hash || c.name != name;
    c.state = p;
    c.name = name;
    if (other) g_queue.insert(p.eid);
}

void ForgetCopy(uint32_t eid) {
    g_copies.erase(eid);
    g_queue.erase(eid);
}

// The standing of the model `name` of `hash` is asked (which names it, so its check starts) or has moved: the copies of
// it are looked at again.
void NoteStanding(uint64_t hash, const std::wstring& name) {
    using Where = PW::Standing::Where;
    const Where where = PW::StandingOf(hash, name).where;
    UE_LOGI("printer_sync: model '%s' (hash %016llx) stands as %s", ue_wrap::log::Text(name).c_str(),
            static_cast<unsigned long long>(hash),
            where == Where::Own    ? "this player's own"
            : where == Where::Host ? "the host's file, written out"
                                   : "a box");
    for (const auto& [eid, c] : g_copies)
        if (c.state.hash == hash && c.name == name) g_queue.insert(eid);
}

void CopiesTick() {
    if (g_queue.empty()) return;
    void* const me = coop::players::Registry::Get().Local();
    for (auto it = g_queue.begin(); it != g_queue.end();) {
        const uint32_t eid = *it;
        const auto found = g_copies.find(eid);
        void* const actor = found != g_copies.end() ? found->second.actor.Get() : nullptr;
        if (!actor) {  // gone, pocketed or stored: its next PrintedState shows it anew
            if (found != g_copies.end()) g_copies.erase(found);
            it = g_queue.erase(it);
            continue;
        }
        Copy& c = found->second;
        const Want w = WantOf(c);
        if (w.shown == c.shown && w.root == c.root) {
            it = g_queue.erase(it);
            continue;
        }
        // A copy made anew would leave a hand holding nothing: it waits to be put down.
        if ((c.ran || w.shown == Shown::Box) && me && E::IsMainPlayerGrabbing(me, actor)) {
            ++it;
            continue;
        }
        g_queue.erase(it);
        Change(eid, c, actor, w);
        return;  // one a tick
    }
}

void ResetCopies() {
    UE_LOGI("printer_sync: client copies at session end (models built %llu, boxes %llu)",
            static_cast<unsigned long long>(g_models), static_cast<unsigned long long>(g_boxes));
    g_copies.clear();
    g_queue.clear();
    g_refused.clear();
    g_boxes = g_models = 0;
}

}  // namespace detail

}  // namespace coop::printer_sync
