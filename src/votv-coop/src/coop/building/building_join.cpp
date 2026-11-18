// coop/building/building_join.cpp -- see coop/building/building_join.h.

#include "coop/building/building_join.h"

#include "coop/building/building_enrol.h"
#include "coop/building/building_lifecycle.h"
#include "coop/building/building_snapshot.h"
#include "coop/dev/building_join_drill.h"
#include "coop/element/building.h"
#include "coop/element/mirror_managers.h"  // BuildingMirrors
#include "coop/element/registry.h"
#include "coop/player/players_registry.h"  // kMaxPeers
#include "ue_wrap/actors/prop.h"           // GetInteractableKeyString
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/class_reask.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"  // DestroyActor
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <string>
#include <vector>

namespace coop::building_join {
namespace {

namespace R   = ue_wrap::reflection;
namespace SG  = ue_wrap::script_gate;
namespace BJD = coop::dev::building_join_drill;

// A nail's own destroy body: it plays a sound and spawns the nail's drop, the item that gives it back.
UE_FACT_FN(kRowNailDestroyed, "building_join", L"nail_C", L"ReceiveDestroyed", Declared);
constexpr int kTag = 0x424A4F4E;  // 'BJON'

// A piece's key and where it stands. A key is not an identity (two copies can share a baked key), so the pieces of one key
// are told apart by where they stand.
struct Spot {
    std::wstring key;
    float        x = 0.f, y = 0.f, z = 0.f;
};

bool SpotLess(const Spot& a, const Spot& b) {
    if (a.key != b.key) return a.key < b.key;
    if (a.x != b.x) return a.x < b.x;
    if (a.y != b.y) return a.y < b.y;
    return a.z < b.z;
}

float Dist2(const Spot& a, const Spot& b) {
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

// The spots the world's pieces held at each slot's capture, sorted.
std::vector<Spot> g_cut[coop::players::kMaxPeers];

// The world generation each slot's cut was taken in: a cut belongs to one world, and the keys of another world's pieces
// read against it would all read as lost (hook_retrieve scopes its in-flight latch by the same stamp,
// src/coop/items/hook_retrieve.cpp).
uint32_t g_cutGen[coop::players::kMaxPeers] = {};

// Destroys under way inside DestroyPiece: while any is, a nail's destroy body is refused.
int g_dropScope = 0;

std::wstring Widen(const std::string& s) {
    std::wstring w;
    w.reserve(s.size());
    for (char c : s) w.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
    return w;
}

void AddSpot(std::vector<Spot>& out, const std::wstring& key, void* actor) {
    ue_wrap::FVector at;  // the world origin when the read fails: such a piece pairs by key and count alone
    ue_wrap::engine::TryGetActorLocation(actor, at);
    out.push_back(Spot{key, at.X, at.Y, at.Z});
}

// The key a live piece carries now, and where it stands.
void CollectCurrent(void* ctx, void* actor, void*) {
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(actor);
    if (coop::building_enrol::WireableKey(key)) AddSpot(*static_cast<std::vector<Spot>*>(ctx), key, actor);
}

// The key a live piece carries now, and the one its row found it with, each where the piece stands.
void CollectHeld(void* ctx, void* actor, void* cls) {
    CollectCurrent(ctx, actor, cls);
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    if (eid == coop::element::kInvalidId) return;
    const coop::element::Building* row = coop::element::BuildingMirrors().Get(eid);
    if (row && !row->OrigKey().empty()) AddSpot(*static_cast<std::vector<Spot>*>(ctx), Widen(row->OrigKey()), actor);
}

// The captured spots no held spot answers for. Of one key the captured and the held spots are paired nearest first, one
// each; a captured spot left without a partner is a copy the host lost (a key held by fewer pieces than were captured under
// it), and it is named by where it stood.
void LostSpots(const std::vector<Spot>& cut, const std::vector<Spot>& held, std::vector<Spot>& lost) {
    size_t c0 = 0;
    while (c0 < cut.size()) {
        size_t c1 = c0;
        while (c1 < cut.size() && cut[c1].key == cut[c0].key) ++c1;
        const auto hb = std::lower_bound(held.begin(), held.end(), cut[c0], [](const Spot& a, const Spot& b) { return a.key < b.key; });
        size_t h0 = static_cast<size_t>(hb - held.begin()), h1 = h0;
        while (h1 < held.size() && held[h1].key == cut[c0].key) ++h1;
        std::vector<bool> usedC(c1 - c0, false), usedH(h1 - h0, false);
        for (size_t pairs = std::min(c1 - c0, h1 - h0); pairs > 0; --pairs) {
            float best = 0.f;
            size_t bc = 0, bh = 0;
            bool any = false;
            for (size_t i = 0; i < usedC.size(); ++i) {
                if (usedC[i]) continue;
                for (size_t j = 0; j < usedH.size(); ++j) {
                    if (usedH[j]) continue;
                    const float d = Dist2(cut[c0 + i], held[h0 + j]);
                    if (!any || d < best) {
                        best = d;
                        bc = i;
                        bh = j;
                        any = true;
                    }
                }
            }
            usedC[bc] = true;
            usedH[bh] = true;
        }
        for (size_t i = 0; i < usedC.size(); ++i)
            if (!usedC[i]) lost.push_back(cut[c0 + i]);
        c0 = c1;
    }
}

SG::Verdict OnNailDestroyedPre(const SG::Call&) {
    return g_dropScope > 0 ? SG::Verdict::Cancel : SG::Verdict::Run;
}

// A piece is waiting on the watch to settle: its poll runs every tick until it has.
bool g_watchWanted = false;

// Whether destroying `actor` can run a nail's destroy body: a nail, or a wall, whose nails go with it through the
// delegates they hold on the props they join (d1, d2).
bool MayRunNailBody(void* actor) {
    // A nail exists only once its class has loaded: with nail_C absent no nail stands to drop anything, so a wall's or a
    // poster's destroy never waits on a watch that a fresh world would never settle.
    if (!ue_wrap::object_index::ClassByName(L"nail_C")) return false;
    void* bases[3];
    size_t n = 0;
    for (const wchar_t* name : {L"nail_C", L"customWall_C", L"customWall_unfinished_C"})
        if (void* cls = ue_wrap::object_index::ClassByName(name)) bases[n++] = cls;
    return n > 0 && R::IsDescendantOfAny(R::ClassOf(actor), bases, n);
}

}  // namespace

void CaptureJoinPieces(int slot) {
    if (!ue_wrap::game_thread::IsGameThread() || slot < 1 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    auto& cut = g_cut[slot];
    cut.clear();
    if (!coop::building_enrol::WalkLivePieces(&CollectCurrent, &cut)) {
        UE_LOGW("building_join: the world could not be walked at slot %d's save cut -- no piece is named gone to it", slot);
        return;
    }
    std::sort(cut.begin(), cut.end(), &SpotLess);
    g_cutGen[slot] = ue_wrap::world_identity::Generation();  // after the walk, which refreshed the world
    UE_LOGI("building_join: slot %d's save cut with %zu piece(s) standing", slot, cut.size());
}

void SendJoinGone(int slot) {
    if (!ue_wrap::game_thread::IsGameThread() || slot < 1 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    if (g_cut[slot].empty() || !coop::building_lifecycle::ActiveSession(coop::net::Role::Host)) return;
    ue_wrap::world_identity::CurrentWorld();  // refreshes the generation: a change of world is observed on a read
    if (g_cutGen[slot] != ue_wrap::world_identity::Generation()) {
        UE_LOGW("building_join: the world changed between slot %d's save cut and its connect replay -- no piece is named "
                "gone to it", slot);
        g_cut[slot].clear();  // a cut of another world is read by no later replay either
        return;
    }
    std::vector<Spot> held;
    if (!coop::building_enrol::WalkLivePieces(&CollectHeld, &held)) {
        UE_LOGW("building_join: the world could not be walked at slot %d's connect replay -- no piece is named gone to it "
                "now, and its cut is kept for the next replay", slot);
        return;
    }
    std::vector<Spot> cut;  // the walk answered: the capture is consumed
    cut.swap(g_cut[slot]);
    std::sort(held.begin(), held.end(), &SpotLess);
    std::vector<Spot> lost;
    LostSpots(cut, held, lost);
    size_t sent = 0, failed = 0;
    const bool goneOff = BJD::CurrentArm() == BJD::Arm::GoneOff;  // [dev] the join drill's red
    for (const Spot& s : lost) {
        if (goneOff) {
            UE_LOGW("building_join: [dev] building_join_drill=gone_off -- key '%ls' is not named gone to slot %d", s.key.c_str(), slot);
            continue;
        }
        if (coop::building_snapshot::SendGone(slot, s.key, ue_wrap::FVector{s.x, s.y, s.z})) ++sent;
        else ++failed;
    }
    UE_LOGI("building_join: slot %d's connect replay -- %zu of its %zu piece(s) are gone since its save was cut%s", slot,
            sent, cut.size(), failed ? " (some did not send)" : "");
}

void ClearJoinPieces(int slot) {
    if (slot >= 0 && slot < static_cast<int>(coop::players::kMaxPeers)) g_cut[slot].clear();
}

void OnSessionEnd() {
    for (auto& cut : g_cut) cut.clear();
}

Destroy DestroyPiece(void* actor) {
    if (!actor || !R::IsLive(actor)) return Destroy::Failed;
    if (MayRunNailBody(actor) && !SG::NameWatchLive(kRowNailDestroyed, kTag)) {
        if (SG::NameWatchSettled(kRowNailDestroyed, kTag)) return Destroy::WatchDead;
        g_watchWanted = true;
        return Destroy::WaitsOnWatch;
    }
    const bool scoped = BJD::CurrentArm() != BJD::Arm::NailDropOff;  // [dev] the join drill's red destroys without the scope
    if (!scoped) {
        static bool sSaid = false;
        if (!sSaid) {
            sSaid = true;
            UE_LOGW("building_join: [dev] building_join_drill=nail_drop_off -- a piece is destroyed without the nail drop suppressed");
        }
    }
    if (scoped) ++g_dropScope;
    const bool ok = ue_wrap::engine::DestroyActor(actor);
    if (scoped) --g_dropScope;
    return ok ? Destroy::Done : Destroy::Failed;
}

bool NailWatchSettled() { return SG::NameWatchSettled(kRowNailDestroyed, kTag); }

void Tick() {
    static bool sTaken = false;
    static bool sSettled = false;
    static ue_wrap::class_reask::Latch sLatch;
    if (sSettled) return;
    if (!sTaken) {
        sTaken = SG::WatchName(kRowNailDestroyed, kTag, &OnNailDestroyedPre, nullptr);
        static bool sSaid = false;
        if (!sTaken && !sSaid) UE_LOGE("building_join: the watch on the nail's destroy was refused -- retried each tick");
        sSaid = !sTaken;
        return;
    }
    // The name resolves when its class has loaded, and a class that never loads costs no work here: the gate asks the
    // class set's moves, and for the load window after one, unless a piece is already waiting on the watch.
    if (!g_watchWanted && !sLatch.Due()) return;
    SG::ResolvePendingNames();
    sSettled = SG::NameWatchSettled(kRowNailDestroyed, kTag);
    if (sSettled && !SG::NameWatchLive(kRowNailDestroyed, kTag))
        UE_LOGE("building_join: the watch on the nail's destroy is dead -- a nail or wall the host names gone is left standing");
}

}  // namespace coop::building_join
