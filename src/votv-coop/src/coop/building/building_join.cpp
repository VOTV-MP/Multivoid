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
#include "ue_wrap/core/log.h"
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

// The keys the world's pieces held at each slot's capture, sorted and unique.
std::vector<std::wstring> g_cut[coop::players::kMaxPeers];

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

// The key a live piece carries now.
void CollectCurrent(void* ctx, void* actor, void*) {
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(actor);
    if (coop::building_enrol::WireableKey(key)) static_cast<std::vector<std::wstring>*>(ctx)->push_back(key);
}

// The key a live piece carries now, and the one its row found it with.
void CollectHeld(void* ctx, void* actor, void* cls) {
    CollectCurrent(ctx, actor, cls);
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    if (eid == coop::element::kInvalidId) return;
    const coop::element::Building* row = coop::element::BuildingMirrors().Get(eid);
    if (row && !row->OrigKey().empty()) static_cast<std::vector<std::wstring>*>(ctx)->push_back(Widen(row->OrigKey()));
}

void SortUnique(std::vector<std::wstring>& v) {
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
}

SG::Verdict OnNailDestroyedPre(const SG::Call&) {
    return g_dropScope > 0 ? SG::Verdict::Cancel : SG::Verdict::Run;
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
    SortUnique(cut);
    g_cutGen[slot] = ue_wrap::world_identity::Generation();  // after the walk, which refreshed the world
    UE_LOGI("building_join: slot %d's save cut with %zu piece key(s) standing", slot, cut.size());
}

void SendJoinGone(int slot) {
    if (!ue_wrap::game_thread::IsGameThread() || slot < 1 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    std::vector<std::wstring> cut;
    cut.swap(g_cut[slot]);
    if (cut.empty() || !coop::building_lifecycle::ActiveSession(coop::net::Role::Host)) return;
    ue_wrap::world_identity::CurrentWorld();  // refreshes the generation: a change of world is observed on a read
    if (g_cutGen[slot] != ue_wrap::world_identity::Generation()) {
        UE_LOGW("building_join: the world changed between slot %d's save cut and its connect replay -- no piece is named "
                "gone to it", slot);
        return;
    }
    std::vector<std::wstring> held;
    if (!coop::building_enrol::WalkLivePieces(&CollectHeld, &held)) {
        UE_LOGW("building_join: the world could not be walked at slot %d's connect replay -- no piece is named gone to it",
                slot);
        return;
    }
    SortUnique(held);
    size_t sent = 0, failed = 0;
    const bool goneOff = BJD::CurrentArm() == BJD::Arm::GoneOff;  // [dev] the join drill's red
    for (const std::wstring& key : cut) {
        if (std::binary_search(held.begin(), held.end(), key)) continue;  // still stands: the joiner's copy is right
        if (goneOff) {
            UE_LOGW("building_join: [dev] building_join_drill=gone_off -- key '%ls' is not named gone to slot %d", key.c_str(), slot);
            continue;
        }
        if (coop::building_snapshot::SendGone(slot, key)) ++sent;
        else ++failed;
    }
    UE_LOGI("building_join: slot %d's connect replay -- %zu of its %zu piece key(s) are gone since its save was cut%s", slot,
            sent, cut.size(), failed ? " (some did not send)" : "");
}

void OnPeerLeftSlot(int slot) {
    if (slot >= 0 && slot < static_cast<int>(coop::players::kMaxPeers)) g_cut[slot].clear();
}

void OnSessionEnd() {
    for (auto& cut : g_cut) cut.clear();
}

bool DestroyPiece(void* actor) {
    if (!actor || !R::IsLive(actor)) return false;
    ++g_dropScope;
    const bool ok = ue_wrap::engine::DestroyActor(actor);
    --g_dropScope;
    return ok;
}

void Tick() {
    static bool sTaken = false;
    static bool sSettled = false;
    if (sSettled) return;
    if (!sTaken) {
        sTaken = SG::WatchName(kRowNailDestroyed, kTag, &OnNailDestroyedPre, nullptr);
        static bool sSaid = false;
        if (!sTaken && !sSaid) UE_LOGE("building_join: the watch on the nail's destroy was refused -- retried each tick");
        sSaid = !sTaken;
        return;
    }
    SG::ResolvePendingNames();
    sSettled = SG::NameWatchSettled(kRowNailDestroyed, kTag);
    if (sSettled && !SG::NameWatchLive(kRowNailDestroyed, kTag))
        UE_LOGE("building_join: the watch on the nail's destroy is dead -- a nail destroyed by the host's word drops its item");
}

}  // namespace coop::building_join
