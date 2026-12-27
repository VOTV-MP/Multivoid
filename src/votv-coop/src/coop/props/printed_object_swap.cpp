// coop/props/printed_object_swap.cpp -- what a client's copy of a printed object shows, and its changes: a box of the
// host's bounds, or the model of this player's own folder or of the host's file written out (coop/printer_model's
// standing of the model). The printer's mirror takes its standing and its load here too. A box turns into the model on
// the same actor, so a hand keeps it; any other change makes the copy anew from its kept state once no player holds or
// carries it and nothing drives it. An actor runs the game's load once. A load that builds nothing leaves a box, and that
// model is not tried again this session. Changes are queued by element id and made one at a time, a due mirror first,
// then the nearest copy: under the join cover one a tick, in play spaced by the last one's time. A look that finds no
// copy to change waits before the next, cover or not. A session loads a bounded count of texture pixels of the host's
// files. A client's alone: the host keeps no copy. Game thread.

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/kerfur_held.h"  // OnPropBound: a kerfur copy waits for the prop it holds
#include "coop/element/identity_create.h"
#include "coop/player/players_registry.h"
#include "coop/printer_model/printer_model.h"
#include "coop/props/copy_lock.h"
#include "coop/props/remote_prop.h"
#include "coop/session/join_curtain_state.h"
#include "printer_internal.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/asset_folder_scope.h"
#include "ue_wrap/devices/printed_model.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_physics.h"
#include "ue_wrap/engine/engine_procmesh.h"
#include "ue_wrap/engine/world_identity.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <unordered_map>
#include <unordered_set>

namespace coop::printer_sync {
using namespace detail;

namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace PW = coop::printer_model;
namespace PD = ue_wrap::printed_model;
namespace AF = ue_wrap::asset_folder_scope;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using ue_wrap::FRotator;
using ue_wrap::FVector;

// In play the next change waits this long after the last one, or three times what that one took. The queue is not
// looked through again for this long after a look that found nothing to change.
constexpr Clock::duration kGap = std::chrono::milliseconds(250);
// The texture pixels of the host's files a session loads: the importer keeps each file's texture for the process.
constexpr uint64_t kPixelsMax = 64ull << 20;

struct Copy {
    N::PrintedStatePayload state{};  // the host's latest: what a copy made anew is built from
    std::wstring name;
    ue_wrap::CachedObjRef actor;
    Shown shown = Shown::Box;
    fs::path root;                   // Shown::Host: the asset folder it was loaded from
    bool ran = false;                // this actor's one load has run
    bool stale = false;              // what it shows was built for another model: made again whatever stands
};
struct Pose {
    FVector at{}, lin{}, ang{};
    FRotator rot{};
    bool read = false;
};

std::unordered_map<uint32_t, Copy> g_copies;  // by element id
std::set<uint32_t> g_queue;                   // the copies to look at again (an insert moves no iterator)
std::unordered_set<uint64_t> g_refused;       // the models not to be loaded again this session
std::unordered_set<std::wstring> g_counted;   // the model folders whose pixels are counted
uint64_t g_pixels = 0;
Clock::time_point g_nextAt{};                 // in play, no queued change before this
Clock::time_point g_lookAt{};                 // no look through the queue before this
uint64_t g_boxes = 0, g_models = 0;
bool g_worldListening = false;

void OnWorldReplaced() noexcept {
    g_copies.clear();
    g_queue.clear();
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

// The pixels of the textures in a model's folder, from their PNG headers.
uint64_t PngPixels(const fs::path& folder) {
    uint64_t sum = 0;
    std::error_code ec;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        const std::wstring leaf = it->path().filename().wstring();
        const bool texture = !_wcsnicmp(leaf.c_str(), L"diffuse_", 8) || !_wcsnicmp(leaf.c_str(), L"pbr_", 4) ||
                             !_wcsnicmp(leaf.c_str(), L"normal_", 7) || !_wcsnicmp(leaf.c_str(), L"emissive_", 9);
        if (!texture || _wcsicmp(it->path().extension().c_str(), L".png")) continue;
        std::ifstream in(it->path(), std::ios::binary);
        unsigned char h[24];
        if (!in.read(reinterpret_cast<char*>(h), sizeof(h)) || std::memcmp(h + 12, "IHDR", 4)) continue;
        const auto be = [&h](int at) {
            return (uint64_t{h[at]} << 24) | (uint64_t{h[at + 1]} << 16) | (uint64_t{h[at + 2]} << 8) | h[at + 3];
        };
        sum += std::min(be(16), uint64_t{0xFFFF}) * std::min(be(20), uint64_t{0xFFFF});
    }
    return sum;
}

// Whether the session still has room for the textures of a host's model in `folder`; counted here when it has. The
// player's own models are never bounded by us.
bool TexturesFit(const fs::path& folder) {
    if (g_counted.count(folder.wstring())) return true;
    const uint64_t pixels = PngPixels(folder);
    if (g_pixels + pixels > kPixelsMax) return false;
    g_pixels += pixels;
    g_counted.insert(folder.wstring());
    return true;
}

// The next queued change waits for this one, which began at `from`.
void Spend(Clock::time_point from) {
    const Clock::time_point now = Clock::now();
    g_nextAt = now + std::max(kGap, (now - from) * 3);
}

// The host's light and bites on a copy just built.
void Dress(void* actor, const Copy& c) {
    Put<int32_t>(actor, L"bites", c.state.bites);
    Put<uint8_t>(actor, L"lightActive", c.state.light);
    // Only a load makes a copy's light: a box has none, and a model that lands later is dressed with the flag.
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
    coop::copy_lock::Unlock(actor, "a printed copy is built on it");   // its body and its pose are written here
    bool model = false;
    if (w.shown != Shown::Box) {
        const char* const why = LoadShown(c.state.hash, c.name, w, [&] {
            const bool ran = PD::Load(actor, true);  // with its properties.cfg
            c.ran = true;
            return ran && R::IsLive(actor) && Get<uint8_t>(actor, L"loaded", 0) != 0;
        });
        model = !why;
        if (why) {
            UE_LOGW("printer_sync: '%ls' for printed eid=%u %s -- a box, and the model is not tried again this session",
                    c.name.c_str(), eid, why);
            if (!R::IsLive(actor) && !(actor = MakeAnew(eid, c, actor, pose))) return nullptr;
        }
    }
    bool built = model;
    c.stale = false;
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
    if (c.stale || c.ran || w.shown == Shown::Box) {  // a stale actor carries the old model's name
        if (!(actor = MakeAnew(eid, c, actor, pose))) return;
    } else {
        static const bool keep = coop::config::ResolveFlag(coop::config_registry::rows::prn_hull_keep);
        if (!keep) ue_wrap::engine::procmesh::Clear(PD::Mesh(actor));  // the box and its hull
    }
    // Another actor, or the model's physics on: a kerfur copy that holds this prop takes it again.
    if ((actor = Raise(eid, c, actor, w, pose))) coop::kerfur_held::OnPropBound(eid, actor);
}

}  // namespace

namespace detail {

Want WantOf(uint64_t hash, const std::wstring& name) {
    const PW::Standing s = PW::StandingOf(hash, name);
    if (s.where == PW::Standing::Where::Box || g_refused.count(hash)) return {};
    if (s.where == PW::Standing::Where::Own) return {Shown::Own, {}};
    return {Shown::Host, s.root};
}

const char* LoadShown(uint64_t hash, const std::wstring& name, const Want& w, const std::function<bool()>& build) {
    static const bool noFolder = coop::config::ResolveFlag(coop::config_registry::rows::prn_resolver_off);
    const Clock::time_point from = Clock::now();
    const char* why = nullptr;
    if (w.shown == Shown::Host && !TexturesFit(w.root / L"meshes" / L"printer" / name)) {
        why = "is past the session's texture pixels";
    } else {
        std::optional<AF::Scope> scope;
        if (w.shown == Shown::Host && !noFolder) {
            fs::path root = w.root;
            root.make_preferred();
            scope.emplace(root.wstring());
        }
        Ours ours;
        if ((scope && !scope->Active()) || !build()) why = "built nothing at its load";
    }
    if (why) g_refused.insert(hash);
    else Spend(from);
    return why;
}

void* ShowCopy(void* actor, const N::PrintedStatePayload& p, const std::wstring& name) {
    if (!g_worldListening) g_worldListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldReplaced);
    g_queue.erase(p.eid);
    Copy& c = g_copies[p.eid];
    c = Copy{};
    c.state = p;
    c.name = name;
    c.actor.Set(actor);
    const Want w = WantOf(c.state.hash, c.name);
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
    if (!other) return;
    c.stale = true;
    g_queue.insert(p.eid);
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

void CopiesTick(bool (*mirror)()) {
    if (g_queue.empty() && !mirror) return;
    const Clock::time_point from = Clock::now();
    const bool covered = coop::join_curtain_state::Get() == coop::join_curtain_state::Request::Shown;
    if (!covered && from < g_nextAt) return;
    if (mirror && mirror()) {  // the running job comes first
        Spend(from);
        return;
    }
    if (from < g_lookAt) return;
    void* const me = coop::players::Registry::Get().Local();
    FVector eye{};
    const bool placed = me && E::TryGetActorLocation(me, eye);
    // The nearest of those that can change now.
    uint32_t pick = 0;
    void* picked = nullptr;
    Want want;
    float best = 0.f;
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
        const Want w = WantOf(c.state.hash, c.name);
        if (!c.stale && w.shown == c.shown && w.root == c.root) {
            it = g_queue.erase(it);
            continue;
        }
        ++it;
        // A copy made anew would leave a hand or a drive holding nothing: it waits until it rests.
        if ((c.stale || c.ran || w.shown == Shown::Box) && coop::remote_prop::IsOwnedHere(actor)) continue;
        float apart = 0.f;
        if (FVector at{}; placed && E::TryGetActorLocation(actor, at)) {
            const float x = at.X - eye.X, y = at.Y - eye.Y, z = at.Z - eye.Z;
            apart = x * x + y * y + z * z;
        }
        if (picked && apart >= best) continue;
        pick = eid;
        picked = actor;
        want = w;
        best = apart;
    }
    if (!picked) {  // every copy left is held or driven: the same look next tick would find the same
        g_lookAt = from + kGap;
        return;
    }
    g_queue.erase(pick);
    Change(pick, g_copies[pick], picked, want);
    Spend(from);
}

void ResetCopies() {
    UE_LOGI("printer_sync: client copies at session end (models built %llu, boxes %llu)",
            static_cast<unsigned long long>(g_models), static_cast<unsigned long long>(g_boxes));
    g_copies.clear();
    g_queue.clear();
    g_refused.clear();
    g_counted.clear();
    g_pixels = 0;
    g_nextAt = {};
    g_lookAt = {};
    g_boxes = g_models = 0;
}

}  // namespace detail

}  // namespace coop::printer_sync
