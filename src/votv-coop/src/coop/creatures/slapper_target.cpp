// coop/creatures/slapper_target.cpp -- see coop/creatures/slapper_target.h.

#include "coop/creatures/slapper_target.h"

#include "coop/creatures/served_player.h"
#include "coop/dev/slapper_red.h"  // [dev] the births drill's red arms
#include "coop/net/session.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_drive_host.h"  // Coast: the host streams the thing's way back

#include "ue_wrap/actors/arir_follower.h"
#include "ue_wrap/actors/prop.h"  // IsDescendantOfProp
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
namespace PD = coop::prop_drive_host;
namespace R  = ue_wrap::reflection;
namespace SP = coop::served_player;
namespace SS = ue_wrap::slapper_summoner;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

UE_FACT_FN(kRowSummonerTick, "slapper_target", L"slapperSummoner_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowSwing, "slapper_target", L"npc_arirFollower_C", L"playerSwing", Declared);
UE_FACT_FN(kRowFinished, "slapper_target", L"arirSlapper_C", L"finished", Declared);
constexpr int kSummonerTag = 0x534c5053;  // 'SLPS'
constexpr int kSwingTag = 0x534c5057;     // 'SLPW'
constexpr int kFinishedTag = 0x534c5046;  // 'SLPF'

constexpr float kGateCm = 5000.f;  // how near the summoner's tick wants the camera it reads, to the thing or its start
constexpr float kMovedCm = 100.f;  // a thing this far from where the tick found it was put back by the tick
// A slapper's own reads: its target, where that player's camera is, how they move.
constexpr uint8_t kSlapperSeams = SP::kPlayerPawn | SP::kPlayerCamera | SP::kPlayerCharacter;

std::atomic<coop::net::Session*> g_session{nullptr};

// Game thread, but for the session pointer.
struct Row {
    ue_wrap::CachedObjRef slapper;
    uint8_t slot = coop::players::kPeerIdHost;
};
std::vector<Row> g_rows;  // the slappers of a deed

// The summoner's tick in its body now: its component, who took its thing, and the thing where the tick found it.
struct Note {
    void*   component = nullptr;
    uint8_t thief = coop::players::kPeerIdHost;
    void*   thing = nullptr;
    FVector from{};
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

bool HostWithGuests() {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == coop::net::Role::Host && s->connected();
}

// The game puts a stolen thing back by a teleport, which reaches no other screen by itself: the host streams the move.
void CarryBack(void* thing, const char* by) {
    if (coop::dev::slapper_red::ThingUnstreamed()) return;
    const bool streamed = PD::Coast(thing, "a stolen thing's way back");
    UE_LOGI("slapper_target: %hs puts its thing back%hs", by, streamed ? "" : "; the move is not streamed");
}

sg::Verdict OnSummonerPre(const sg::Call& call) {
    EndServe();  // a tick whose POST was skipped
    if (!HostWithGuests()) return sg::Verdict::Run;
    SS::State summoner{};
    FVector thing{};
    if (!SS::Read(call.object, summoner) || summoner.spawned) return sg::Verdict::Run;
    if (!E::TryGetActorLocation(summoner.thing, thing) ||
        Dist2(thing, summoner.start) <= summoner.radius * summoner.radius)
        return sg::Verdict::Run;
    const uint8_t thief = SP::NearestSlot(thing, &InThisWorld).value_or(coop::players::kPeerIdHost);
    ServeReader(call.object, thing, summoner.start);
    g_note = Note{call.object, thief, summoner.thing, thing};
    return sg::Verdict::Run;
}

void OnSummonerPost(const sg::Call& /*call*/) {
    FVector at{};
    if (g_note.thing && E::TryGetActorLocation(g_note.thing, at) && Dist2(at, g_note.from) > kMovedCm * kMovedCm)
        CarryBack(g_note.thing, "a summoner");
    EndServe();
}

// `finished` moves the slapper's stolen thing back to its place within the call.
void OnFinishedPost(const sg::Call& call) {
    if (!HostWithGuests()) return;
    if (void* const thing = AF::StolenThing(call.object)) CarryBack(thing, "a slapper");
}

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

// `playerSwing` measures the swinger from player pawn 0: for the span of the host's own swing the pawn is the host's. A
// guest's swing, which the host runs as that guest's act, is measured from the guest (coop/world/arir_rep_sync).
bool HostsSwingAtGuestsSlapper(const sg::Call& call) {
    const Row* const row = RowOf(call.object);
    return row && row->slot != coop::players::kPeerIdHost && !SP::ActScope::On(call.object);
}

sg::Verdict OnSwingPre(const sg::Call& call) {
    if (HostsSwingAtGuestsSlapper(call)) SP::Unserve(call.object);
    return sg::Verdict::Run;
}

void OnSwingPost(const sg::Call& call) {
    if (HostsSwingAtGuestsSlapper(call)) ServeSlapper(call.object, RowOf(call.object)->slot);
}

void SayRefused() {
    static bool s_said = false;
    if (s_said) return;
    s_said = true;
    UE_LOGE("slapper_target: a player-0 seam is refused -- a guest's slapper reads the host as its player");
}

// Whose deed a slapper born on `srcObj`'s run answers; none for a birth of no deed. A summoner's birth outside a noted
// tick and a prop's own birth (the notepad's, the crate's) are the host's.
std::optional<uint8_t> DeedOf(void* srcObj) {
    if (srcObj && srcObj == g_note.component) return g_note.thief;
    if (g_deed >= 0) return static_cast<uint8_t>(g_deed);
    if (srcObj && (R::NameEquals(R::NameOf(R::ClassOf(srcObj)), L"slapperSummoner_C") ||
                   ue_wrap::prop::IsDescendantOfProp(srcObj)))
        return coop::players::kPeerIdHost;
    return std::nullopt;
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
                "is the host's deed, a slapper only near the host; the thing goes back on the host alone");
    if (!sg::WatchName(kRowSwing, kSwingTag, &OnSwingPre, &OnSwingPost))
        UE_LOGW("slapper_target: the script gate refused the watch on npc_arirFollower_C.playerSwing -- the host's "
                "swing at a guest's slapper is measured from that guest");
    if (!sg::WatchName(kRowFinished, kFinishedTag, nullptr, &OnFinishedPost))
        UE_LOGE("slapper_target: the script gate refused the watch on arirSlapper_C.finished -- a thing a slapper puts "
                "back goes back on the host alone");
}

void OnBorn(void* slapper, void* srcObj) {
    const std::optional<uint8_t> slot = DeedOf(srcObj);
    if (!slot) return;
    Row row;
    row.slapper.Set(slapper);
    row.slot = *slot;
    g_rows.push_back(row);
    UE_LOGI("slapper_target: a slapper of %ls hunts slot %u",
            srcObj ? R::ClassNameOf(srcObj).c_str() : L"nothing", static_cast<unsigned>(*slot));
    if (*slot != coop::players::kPeerIdHost) ServeSlapper(slapper, *slot);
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

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    EndServe();
    g_deed = -1;
    // The session lives on, and so do the host's slappers and their records; a leaver's went with OnPeerLeft.
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) return;
    g_rows.clear();
    g_session.store(nullptr, std::memory_order_release);
}

std::optional<uint8_t> Hunted(void* slapper) {
    const Row* const row = RowOf(slapper);
    return row ? std::optional<uint8_t>(row->slot) : std::nullopt;
}

}  // namespace coop::slapper_target
