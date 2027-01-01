// coop/creatures/slapper_target.cpp -- see coop/creatures/slapper_target.h.

#include "coop/creatures/slapper_target.h"

#include "coop/creatures/served_player.h"
#include "coop/dev/slapper_red.h"  // [dev] the births drill's red arms
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/actors/slapper_summoner.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"  // ReadMainPlayerCameraLocation
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstddef>
#include <vector>

namespace coop::slapper_target {
namespace {

namespace AF = ue_wrap::arir_follower;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace SP = coop::served_player;
namespace SS = ue_wrap::slapper_summoner;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

UE_FACT_FN(kRowSummonerTick, "slapper_target", L"slapperSummoner_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowSwing, "slapper_target", L"npc_arirFollower_C", L"playerSwing", Declared);
constexpr int kSummonerTag = 0x534c5053;  // 'SLPS'
constexpr int kSwingTag = 0x534c5057;     // 'SLPW'

constexpr float kGateCm = 5000.f;  // how near the summoner's tick wants the camera it reads, to the thing or its start
// A slapper's own reads: its target, where that player's camera is, how they move.
constexpr uint8_t kSlapperSeams = SP::kPlayerPawn | SP::kPlayerCamera | SP::kPlayerCharacter;

std::atomic<coop::net::Session*> g_session{nullptr};

// Game thread, but for the session pointer.
struct Row {
    ue_wrap::CachedObjRef slapper;
    uint8_t slot = coop::players::kPeerIdHost;
};
std::vector<Row> g_rows;  // the slappers whose deed is known

// The summoner's tick in its body now: its component, and who took its thing.
struct Note {
    void*   component = nullptr;
    uint8_t thief = coop::players::kPeerIdHost;
};
Note g_note;

int g_deed = -1;  // the slot of the open DeedScope, -1 with none

float Dist2(const FVector& a, const FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return x * x + y * y + z * z;
}

// A player who stands in this world, and not in a visited map.
bool InThisWorld(uint8_t slot) {
    return slot == coop::players::kPeerIdHost ? !coop::level_visit::CurrentLevel() : !coop::level_visit::SlotBelow(slot);
}

// The player the gate's camera read answers: the host when it is near the thing or the start (the read stays as
// written), else the first guest who is; with nobody near, as written.
void ServeReader(void* component, const FVector& thing, const FVector& start) {
    const auto near = [&](const FVector& at) {
        return Dist2(at, thing) < kGateCm * kGateCm || Dist2(at, start) < kGateCm * kGateCm;
    };
    auto& players = coop::players::Registry::Get();
    FVector at{};
    void* const host = players.Local();
    if (host && E::ReadMainPlayerCameraLocation(host, at) && near(at)) return;
    if (coop::dev::slapper_red::GateUnserved()) return;
    for (uint8_t slot = 1; slot < coop::players::kMaxPeers; ++slot) {
        coop::RemotePlayer* const guest = players.Puppet(slot);
        if (!guest || !guest->valid() || !guest->HasPose() || !InThisWorld(slot)) continue;
        if (!E::TryGetActorLocation(guest->GetActor(), at) || !near(at)) continue;
        SP::Serve(component, slot, SP::kPlayerCamera);
        return;
    }
}

void EndServe() {
    if (!g_note.component) return;
    SP::Unserve(g_note.component);
    g_note = Note{};
}

sg::Verdict OnSummonerPre(const sg::Call& call) {
    EndServe();  // a tick whose POST was skipped
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host || !s->connected()) return sg::Verdict::Run;
    SS::State summoner{};
    FVector thing{};
    if (!SS::Read(call.object, summoner) || summoner.spawned) return sg::Verdict::Run;
    if (!E::TryGetActorLocation(summoner.thing, thing) ||
        Dist2(thing, summoner.start) <= summoner.radius * summoner.radius)
        return sg::Verdict::Run;
    const uint8_t thief = SP::NearestSlot(thing, &InThisWorld).value_or(coop::players::kPeerIdHost);
    ServeReader(call.object, thing, summoner.start);
    g_note = Note{call.object, thief};
    return sg::Verdict::Run;
}

void OnSummonerPost(const sg::Call& /*call*/) { EndServe(); }

// The slapper and the sub-pawn that walks its route read `slot`'s player. A seam that is not ready yet is asked again
// by the next tick; false when one is refused for good.
bool ServeSlapper(void* slapper, uint8_t slot) {
    if (SP::SeamsRefused(kSlapperSeams)) return false;
    if (coop::dev::slapper_red::TargetUnserved()) return true;
    if (SP::ServedSlot(slapper) != slot) SP::Serve(slapper, slot, kSlapperSeams);
    void* const sub = AF::SubPawn(slapper);
    if (sub && SP::ServedSlot(sub) != slot) SP::Serve(sub, slot, SP::kPlayerCharacter);
    return true;
}

const Row* RowOf(void* slapper) {
    for (const Row& row : g_rows)
        if (row.slapper.Is(slapper)) return &row;
    return nullptr;
}

// `playerSwing` is the host's own swing, which the slapper measures from player pawn 0: for the span of that body the
// pawn is the host's.
sg::Verdict OnSwingPre(const sg::Call& call) {
    if (const Row* const row = RowOf(call.object); row && row->slot != coop::players::kPeerIdHost)
        SP::Unserve(call.object);
    return sg::Verdict::Run;
}

void OnSwingPost(const sg::Call& call) {
    if (const Row* const row = RowOf(call.object); row && row->slot != coop::players::kPeerIdHost)
        ServeSlapper(call.object, row->slot);
}

void SayRefused() {
    static bool s_said = false;
    if (s_said) return;
    s_said = true;
    UE_LOGE("slapper_target: a player-0 seam is refused -- a guest's slapper reads the host as its player");
}

}  // namespace

DeedScope::DeedScope(uint8_t slot) : outer_(g_deed) {
    if (!coop::dev::slapper_red::DeedUnnoted()) g_deed = slot;
}
DeedScope::~DeedScope() { g_deed = outer_; }

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    static bool s_watched = false;
    if (s_watched) return;
    s_watched = true;
    if (!sg::WatchName(kRowSummonerTick, kSummonerTag, &OnSummonerPre, &OnSummonerPost))
        UE_LOGE("slapper_target: the script gate refused the watch on slapperSummoner_C.ReceiveTick -- a guest's theft "
                "is the host's deed, and brings a slapper only near the host");
    if (!sg::WatchName(kRowSwing, kSwingTag, &OnSwingPre, &OnSwingPost))
        UE_LOGW("slapper_target: the script gate refused the watch on npc_arirFollower_C.playerSwing -- the host's "
                "swing at a guest's slapper is measured from that guest");
}

void OnBorn(void* slapper, void* srcObj) {
    const uint8_t slot = srcObj && srcObj == g_note.component ? g_note.thief
                         : g_deed >= 0                        ? static_cast<uint8_t>(g_deed)
                                                              : coop::players::kPeerIdHost;
    Row row;
    row.slapper.Set(slapper);
    row.slot = slot;
    g_rows.push_back(row);
    UE_LOGI("slapper_target: a slapper of %ls hunts slot %u",
            srcObj ? R::ClassNameOf(srcObj).c_str() : L"nothing", static_cast<unsigned>(slot));
    if (slot != coop::players::kPeerIdHost) ServeSlapper(slapper, slot);
}

void Tick() {
    if (g_rows.empty()) return;
    std::erase_if(g_rows, [](const Row& row) {
        void* const slapper = row.slapper.Get();
        if (!slapper) return true;
        if (row.slot == coop::players::kPeerIdHost || ServeSlapper(slapper, row.slot)) return false;
        SayRefused();
        SP::Unserve(slapper);
        return true;
    });
}

void OnPeerLeft(uint8_t slot) {
    if (coop::dev::slapper_red::LeaverStays()) return;
    // From the back, each record gone before its slapper's graph is run.
    for (size_t i = g_rows.size(); i-- > 0;) {
        if (g_rows[i].slot != slot) continue;
        void* const slapper = g_rows[i].slapper.Get();
        g_rows.erase(g_rows.begin() + static_cast<std::ptrdiff_t>(i));
        if (!slapper) continue;
        if (AF::RunGraph(slapper, AF::kEntryRunAway))
            UE_LOGI("slapper_target: slot %u left; its slapper walks off", static_cast<unsigned>(slot));
        else
            UE_LOGW("slapper_target: slot %u left and its slapper could not be sent away", static_cast<unsigned>(slot));
    }
}

void OnDisconnect() {
    EndServe();
    g_rows.clear();
    g_session.store(nullptr, std::memory_order_release);
}

std::optional<uint8_t> Hunted(void* slapper) {
    const Row* const row = RowOf(slapper);
    return row ? std::optional<uint8_t>(row->slot) : std::nullopt;
}

}  // namespace coop::slapper_target
