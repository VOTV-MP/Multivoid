// coop/dev/host_keep_drill.cpp -- see coop/dev/host_keep_drill.h.

#include "coop/dev/host_keep_drill.h"

#include "atv_spawn_near.h"  // co-located private header

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/host_keep_things.h"
#include "coop/interactables/atv_passenger.h"
#include "coop/interactables/atv_seat_table.h"
#include "coop/interactables/atv_sync_internal.h"  // FindEntryMutable
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"  // Local, kMaxPeers
#include "coop/player/roster_ledger.h"     // Occupied: the last client's row is gone
#include "coop/props/prop_snapshot.h"      // IsBracketClosed: a joiner's snapshot is over
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/event_fire_sync.h"  // HostFire: the game's own alien sounds

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/ambient_creature.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"  // ReadMainPlayerSittingOn

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::host_keep_drill {
namespace {

namespace AC = ue_wrap::ambient_creature;
namespace E = ue_wrap::engine;
namespace PS = harness::autotest::peer_signal;
namespace R = ue_wrap::reflection;
namespace SN = coop::dev::atv_spawn_near;
namespace fam = coop::net::ambient_fixture;
using coop::rig_verdict::Outcome;

constexpr const char* kTag = "host-keep";
// A bound says INVALID: the host's, from each phase's start to its event; the client's, from its join being over to its copy.
constexpr auto kBound = std::chrono::seconds(240);
// The host's word to the client: a FAIL or INVALID it has judged ends the client's wait, and the kept fixture's number is
// said again at the connect snapshot, since a signal counts only when written after the reader's own drill began.
constexpr const char* kHostSaidSignal = "host-keep-host-said";
constexpr const char* kKeptIdSignal = "host-keep-kept-id";
constexpr const char* kEventBeganSignal = "host-keep-event-began";
constexpr const char* kJoinedSignal = "host-keep-joined";
constexpr auto kPeekEvery = std::chrono::milliseconds(250);
// The event arm's event: the game's alien sounds, whose noisers each register at setEvent (event_active_sync's row).
constexpr const char* kEventRow = "alienSounds";
// The ATV arm: its ATV is born this far from the host, inside the judge's reach, and its driver's row is written for a slot
// no player of this run holds.
constexpr float kAtvBesideCm = 250.f;
constexpr float kAtvStillCms = 20.f;  // an ATV at rest: its speed under this
constexpr int   kAtvStillReads = 4;    // that many reads in a row: one just made reads still before it drops onto its wheels
constexpr uint8_t kAtvDriver = coop::players::kMaxPeers - 4;

enum class Arm : uint8_t { Off, Fixture, EventElapsed, EventAlone, AtvSeat, Things };
enum class HostPhase : uint8_t { WaitJoin, Joined, Firing, Spawned, Fired, Alone, Awaiting, Done };

HostPhase g_host = HostPhase::WaitJoin;
bool      g_armSaid = false;
bool      g_clientDone = false;
std::chrono::steady_clock::time_point g_since{};  // HOST: its phase began; CLIENT: its join was over
std::chrono::steady_clock::time_point g_nextPeek{};

// The fixture arm's two arrows, and the numbers the lane gave them.
void*    g_arrowA = nullptr;
void*    g_arrowB = nullptr;
int32_t  g_arrowBIndex = -1;
uint32_t g_idA = 0;
uint32_t g_idB = 0;
std::vector<uint32_t> g_copyIds;  // CLIENT: the numbers of the host's warp arrows held here (copied or bound)

// The ATV arm's ATV on the host, and the key the lane holds it under once its driver's row is written.
ue_wrap::CachedObjRef g_atv;
std::wstring g_atvKey;
int g_atvStill = 0;  // reads in a row that found it at rest

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::host_keep_drill);
        if (v == "fixture") return Arm::Fixture;
        if (v == "event_elapsed") return Arm::EventElapsed;
        if (v == "event_alone") return Arm::EventAlone;
        if (v == "atv_seat") return Arm::AtvSeat;
        if (v == "things") return Arm::Things;
        return Arm::Off;
    }();
    return arm;
}

bool IsEventArm() { return CurrentArm() == Arm::EventElapsed || CurrentArm() == Arm::EventAlone; }

// The dispatcher's host_alone_wipe is every host-keeps row's red but event_alone's (event_begin_needs_peer), and the lines
// say which is set.
std::string ArmName() {
    static const bool wipe = coop::config::ResolveFlag(::coop::config_registry::rows::host_alone_wipe);
    static const bool needsPeer = coop::config::ResolveFlag(::coop::config_registry::rows::event_begin_needs_peer);
    static const bool noWisp = coop::config::ResolveEnum(::coop::config_registry::rows::join_walk_red) == "nowisp";
    static const bool noEnd = coop::config::ResolveEnum(::coop::config_registry::rows::hook_retrieve_red) == "noend";
    std::string arm = CurrentArm() == Arm::EventElapsed ? "event_elapsed"
                      : CurrentArm() == Arm::EventAlone ? "event_alone"
                      : CurrentArm() == Arm::AtvSeat    ? "atv_seat"
                      : CurrentArm() == Arm::Things     ? "things"
                                                        : "fixture";
    if (wipe) arm += "+host_alone_wipe";
    if (needsPeer) arm += "+event_begin_needs_peer";
    if (noWisp) arm += "+join_walk_red=nowisp";
    if (noEnd) arm += "+hook_retrieve_red=noend";
    return arm;
}

// The rejoined client is a second process of the run: the rig sets the rejoin variable for it alone.
int LifeOf() {
    static const int life = coop::config::ReadEnv("VOTVCOOP_HOST_KEEP_DRILL_REJOIN") == "1" ? 2 : 1;
    return life;
}

// The number the host kept, one mark per client life: the rejoined client reads this run's marks since its first life, and
// the life-1 number must not stand for the number the second connect snapshot sent.
std::string KeptIdName(int life) { return std::string(kKeptIdSignal) + "_" + std::to_string(life); }

// The host's FAIL or INVALID: said to the rig, and left for the client to read.
template <class... Args>
void HostSays(Outcome o, const char* fmt, Args... args) {
    coop::rig_verdict::Say(kTag, o, fmt, args...);
    PS::Mark(kHostSaidSignal, o == Outcome::Fail ? "FAIL" : "INVALID");
    g_host = HostPhase::Done;
}

long long SecondsSince(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - t).count();
}

bool ArrowBLive() { return g_arrowB && R::IsLiveByIndex(g_arrowB, g_arrowBIndex); }

// The first client's join is over: the host makes two arrows, as the field drill makes the picnic's.
void SpawnArrows(int slot) {
    ue_wrap::FVector me{};
    void* pawn = coop::players::Registry::Get().Local();
    if (!pawn || !E::TryGetActorLocation(pawn, me)) return;  // the host's player is not up yet
    g_arrowA = AC::SpawnFixtureOf(L"arirShipVanishing_C", {me.X, me.Y + 1500.f, me.Z + 100.f}, {0.f, 0.f, 0.f});
    g_arrowB = AC::SpawnFixtureOf(L"arirShipVanishing_C", {me.X + 300.f, me.Y + 1500.f, me.Z + 100.f}, {0.f, 90.f, 0.f});
    if (!g_arrowA || !g_arrowB) {
        HostSays(Outcome::Invalid, "the warp arrows did not spawn");
        return;
    }
    g_arrowBIndex = R::InternalIndexOf(g_arrowB);
    UE_LOGI("host-keep: [H] arm %s -- slot %d's join is over; two warp arrows made, their numbers are awaited", ArmName().c_str(),
            slot);
    g_host = HostPhase::Spawned;
    g_since = std::chrono::steady_clock::now();
}

// The host runs the game's alien sounds, whose noisers each register at setEvent; the watch emits the event to a client, if
// one is there, as any host fire.
bool FireAlienSounds() {
    if (!coop::event_fire_sync::HostFire(coop::event_fire_sync::FireKind::SpecialEvent, L"alienSounds", L"None")) {
        HostSays(Outcome::Invalid, "the host's alien sounds were refused");
        return false;
    }
    g_host = HostPhase::Spawned;
    g_since = std::chrono::steady_clock::now();
    return true;
}

// The first client's join is over. event_elapsed fires the event now, with the client there; event_alone says so and waits
// for the client to leave, then fires it with the host alone.
void JoinOver(int slot) {
    if (CurrentArm() == Arm::EventAlone) {
        PS::Mark(kJoinedSignal, "joined");
        UE_LOGI("host-keep: [H] arm %s -- slot %d's join is over; the alien sounds wait for the host to be alone",
                ArmName().c_str(), slot);
        g_host = HostPhase::Joined;
        return;
    }
    if (FireAlienSounds())
        UE_LOGI("host-keep: [H] arm %s -- slot %d's join is over; the alien sounds are fired, their begin is awaited",
                ArmName().c_str(), slot);
}

// The ATV arm: the first client's join is over, so the host puts an ATV of its own on the NavMesh beside itself.
void SpawnAtv(int slot) {
    ue_wrap::FVector me{};
    void* pawn = coop::players::Registry::Get().Local();
    if (!pawn || !E::TryGetActorLocation(pawn, me)) return;  // the host's player is not up yet
    SN::Spawned sp;
    for (int b = 0; b < 8 && !sp.actor; ++b) {
        const float a = static_cast<float>(b) * 6.2831853f / 8.f;
        SN::SpawnAtNav(pawn, {me.X + kAtvBesideCm * std::cos(a), me.Y + kAtvBesideCm * std::sin(a), me.Z}, sp);
    }
    if (!sp.actor) {
        HostSays(Outcome::Invalid, "no ATV was put beside the host: %s (%s)", sp.what, static_cast<const char*>(sp.got));
        return;
    }
    g_atv.Set(sp.actor);
    UE_LOGI("host-keep: [H] arm %s -- slot %d's join is over; an ATV made beside the host, its key is awaited", ArmName().c_str(),
            slot);
    g_host = HostPhase::Spawned;
    g_since = std::chrono::steady_clock::now();
}

// The host's ride as this machine holds it: the ATV's row names slot 0, the player sits, the rider's record stands.
struct Ride {
    bool row = false;
    bool sits = false;
    bool record = false;
};

Ride ReadRide() {
    Ride r;
    uint8_t rows[coop::atv_seat_table::kPassengerSeats];
    if (coop::atv_seat_table::PassengerRows(g_atvKey, rows))
        for (const uint8_t slot : rows) r.row = r.row || slot == 0;
    void* me = coop::players::Registry::Get().Local();
    void* on = nullptr;
    r.sits = me && E::ReadMainPlayerSittingOn(me, on) && on;
    r.record = coop::atv_passenger::IsRiderPress();  // the rider module's record; read last, a stale one is dropped by the read
    return r;
}

// The host takes a passenger seat of that ATV by the rider module's own request. The judge gives a passenger seat on a driven
// ATV alone, so the driver's row is written first, once the lane's table holds the ATV.
void AtvBoardStep() {
    void* const atv = g_atv.Get();
    if (!atv) {
        HostSays(Outcome::Invalid, "the drill's ATV is gone before the host sat on it");
        return;
    }
    if (g_atvKey.empty()) {
        std::wstring key;
        const char* bad = nullptr;
        const SN::Key state = SN::KeyOf(atv, &key, &bad);
        if (state == SN::Key::Bad) HostSays(Outcome::Invalid, "%s", bad);
        if (state != SN::Key::Ok) return;
        coop::atv_sync::AtvEntry* const e = coop::atv_sync::FindEntryMutable(key);
        if (!e) return;
        coop::atv_seat_table::SetSeat(*e, kAtvDriver, 0, "the host-keeps drill", false);
        g_atvKey = key;
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now < g_nextPeek) return;
    g_nextPeek = now + kPeekEvery;
    Ride r = ReadRide();
    if (!r.record) {
        const ue_wrap::FVector v = E::GetActorVelocity(atv);
        g_atvStill = std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z) <= kAtvStillCms ? g_atvStill + 1 : 0;
        if (g_atvStill < kAtvStillReads) return;
        // Judged and answered inside the call, so the seat is read back in this tick, ahead of the stamp the client waits for.
        coop::atv_passenger::TryBoard(atv);
        r = ReadRide();
    }
    if (!r.record || !r.row || !r.sits) return;
    UE_LOGI("host-keep: [H] arm %s: the host rides a passenger seat of ATV '%ls'; the last client's leaving is awaited",
            ArmName().c_str(), g_atvKey.c_str());
    g_host = HostPhase::Fired;
}

// The game may end the sit by itself (the ATV rolls, the player falls). While the client is still here that is no verdict: the
// host sits down again. The last leave moves the phase on inside the teardown, so what it ends is never read here.
void AtvRideStep() {
    const auto now = std::chrono::steady_clock::now();
    if (now < g_nextPeek) return;
    g_nextPeek = now + kPeekEvery;
    const Ride r = ReadRide();
    if (r.record && r.row && r.sits) return;
    UE_LOGI("host-keep: [H] arm %s: the ride ended before the last client left; the host sits down again", ArmName().c_str());
    g_atvStill = 0;
    g_host = HostPhase::Spawned;
    g_since = now;
}

// Judged at the first tick the roster holds no client: the teardown has run, and every leaver's departure with it.
void AtvJudgeAlone() {
    for (int i = 1; i < static_cast<int>(coop::players::kMaxPeers); ++i)
        if (coop::roster_ledger::Occupied(i)) return;
    const Ride r = ReadRide();
    if (!r.record || !r.row || !r.sits) {
        HostSays(Outcome::Fail,
                 "arm %s: the last client's leaving ended the host's ride: the rider's record %s, the ATV's row %s "
                 "slot 0, the player %s", ArmName().c_str(), r.record ? "stands" : "is gone",
                 r.row ? "still names" : "no longer names", r.sits ? "still sits" : "stands");
        return;
    }
    UE_LOGI("host-keep: [H] arm %s: the host is alone and still rides: its record stands, the ATV's row names slot 0, the player "
            "sits; the rejoiner's copy is awaited", ArmName().c_str());
    g_host = HostPhase::Awaiting;
}

void TickHost(coop::net::Session& s) {
    const bool bounded = g_host == HostPhase::Spawned || g_host == HostPhase::Alone;
    if (bounded && std::chrono::steady_clock::now() - g_since > kBound) {
        HostSays(Outcome::Invalid, "no event came %lld s after the %s phase began", SecondsSince(g_since),
                 g_host == HostPhase::Alone ? "alone" : "spawned");
        return;
    }
    if (CurrentArm() == Arm::AtvSeat && g_host == HostPhase::Spawned) {
        AtvBoardStep();
        return;
    }
    if (CurrentArm() == Arm::AtvSeat && g_host == HostPhase::Fired) {
        AtvRideStep();
        return;
    }
    if (CurrentArm() == Arm::AtvSeat && g_host == HostPhase::Alone) {
        AtvJudgeAlone();
        return;
    }
    if (g_host == HostPhase::Firing) {
        if (FireAlienSounds()) UE_LOGI("host-keep: [H] arm %s -- the host is alone; the alien sounds are fired, their begin is awaited",
                                       ArmName().c_str());
        return;
    }
    if (g_host == HostPhase::Spawned && CurrentArm() == Arm::Fixture && g_idA && g_idB) {
        // Both numbers are given: the first arrow ends, so the second's number is one a count begun again could not give it.
        AC::Destroy(g_arrowA);
        PS::Mark(KeptIdName(1).c_str(), std::to_string(g_idB));
        UE_LOGI("host-keep: [H] arm %s: arrow A (fixture %u) ended, arrow B keeps fixture %u; the last client's leaving is awaited",
                ArmName().c_str(), g_idA, g_idB);
        g_host = HostPhase::Fired;
        return;
    }
    if (g_host != HostPhase::WaitJoin) return;
    for (int i = 1; i < static_cast<int>(coop::players::kMaxPeers); ++i)
        if (s.IsSlotWorldReady(i) && coop::prop_snapshot::IsBracketClosed(i)) {
            if (CurrentArm() == Arm::Fixture) SpawnArrows(i);
            else if (CurrentArm() == Arm::AtvSeat) SpawnAtv(i);
            else JoinOver(i);
            return;
        }
}

// The fixture arm's client: a copy of the host's kept arrow, found by the number the host said.
void ClientFixtureStep() {
    std::string kept;
    if (!PS::Peek(KeptIdName(LifeOf()).c_str(), kept) || g_copyIds.empty()) return;
    const uint32_t id = static_cast<uint32_t>(std::strtoul(kept.c_str(), nullptr, 10));
    const bool has = std::find(g_copyIds.begin(), g_copyIds.end(), id) != g_copyIds.end();
    if (LifeOf() == 1) {
        if (!has) return;
        g_clientDone = true;
        UE_LOGI("host-keep: LIFE1 DONE -- this client's copy of the host's warp arrow %u stands; the rig kills this client", id);
        return;
    }
    g_clientDone = true;
    coop::rig_verdict::Say(kTag, has ? Outcome::Pass : Outcome::Fail,
                           "arm %s: the lone rejoiner's copy of the host's warp arrow %s the number the host kept (%u)",
                           ArmName().c_str(), has ? "has" : "lacks", id);
}

// The event arms' client: life 1 ends on the host's word (event_elapsed: the event began; event_alone: this join is over),
// which is the rig's cue to kill it; life 2 is judged where the host's snapshot arrives (NoteEventSnapshot).
void ClientEventStep() {
    std::string word;
    const char* signal = CurrentArm() == Arm::EventAlone ? kJoinedSignal : kEventBeganSignal;
    if (LifeOf() != 1 || !PS::Peek(signal, word)) return;
    g_clientDone = true;
    UE_LOGI("host-keep: LIFE1 DONE -- the host said '%s'; the rig kills this client", word.c_str());
}

// The ATV arm's client: the host's passenger row as this client's copy holds it. Life 1 ends on it, the rig's cue to kill the
// client; life 2 has it from the stamp every joiner gets.
void ClientAtvStep() {
    if (!coop::atv_seat_table::PassengerAnywhere(0)) return;
    g_clientDone = true;
    if (LifeOf() == 1) {
        UE_LOGI("host-keep: LIFE1 DONE -- this client's copy holds the host in a passenger seat; the rig kills this client");
        return;
    }
    coop::rig_verdict::Say(kTag, Outcome::Pass, "arm %s: the lone rejoiner's copy holds the host in a passenger seat",
                           ArmName().c_str());
}

void TickClient() {
    if (g_clientDone) return;
    if (!coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return;
    const auto now = std::chrono::steady_clock::now();
    if (g_since == std::chrono::steady_clock::time_point{}) g_since = now;
    if (now >= g_nextPeek) {
        g_nextPeek = now + kPeekEvery;
        std::string said;
        if (PS::Peek(kHostSaidSignal, said)) {
            UE_LOGI("host-keep: [C] the host judged %s -- this client's wait ends (life %d)", said.c_str(), LifeOf());
            g_clientDone = true;
            return;
        }
        if (CurrentArm() == Arm::Fixture) ClientFixtureStep();
        else if (CurrentArm() == Arm::AtvSeat) ClientAtvStep();
        else ClientEventStep();
        if (g_clientDone) return;
    }
    if (now - g_since > kBound) {
        coop::rig_verdict::Say(kTag, Outcome::Invalid, "what this arm waits for from the host did not arrive %lld s after "
                               "this client's join (life %d)", SecondsSince(g_since), LifeOf());
        g_clientDone = true;
    }
}

}  // namespace

bool Armed() { return CurrentArm() != Arm::Off; }

void Init() {
    if (CurrentArm() == Arm::Off) return;
    if (!PS::Begin(kTag)) g_host = HostPhase::Done;  // says its own INVALID line: VOTVCOOP_CAN_DIR is the peers' shared folder
    else UE_LOGI("host-keep: signal clock started, dir='%s'", PS::Dir().c_str());
}

void Tick(coop::net::Session& session) {
    if (CurrentArm() == Arm::Off || !session.running()) return;
    const bool host = session.role() == coop::net::Role::Host;
    if (CurrentArm() == Arm::Things) {   // its own module (coop/dev/host_keep_things); Done here is a failed Init
        if (g_host == HostPhase::Done) return;
        if (!g_armSaid) {
            g_armSaid = true;
            UE_LOGI("host-keep: [%c] armed, arm %s, life %d -- %s", host ? 'H' : 'C', ArmName().c_str(), LifeOf(),
                    host ? "making its things, then removing them while the rejoiner loads and once it has judged"
                         : "waiting for the host's things");
        }
        host_keep_things::Tick(session, LifeOf(), ArmName());
        return;
    }
    if (!g_armSaid) {
        g_armSaid = true;
        const char* what = host ? "firing the alien sounds (with the client there, or once the host is alone), then judging "
                                  "the next join snapshot"
                                : "waiting for the host's alien sounds and its join snapshot";
        if (CurrentArm() == Arm::Fixture)
            what = host ? "making two warp arrows once a client's join is over, then judging the next connect snapshot"
                        : "waiting for the host's warp arrows to arrive as copies";
        else if (CurrentArm() == Arm::AtvSeat)
            what = host ? "riding an ATV of its own once a client's join is over, then judging the ride once it is alone"
                        : "waiting for the host's passenger row";
        UE_LOGI("host-keep: [%c] armed, arm %s, life %d -- %s", host ? 'H' : 'C', ArmName().c_str(), LifeOf(), what);
    }
    if (host) TickHost(session); else TickClient();
}

void NoteHostAlone() {
    if (CurrentArm() == Arm::Things) {
        host_keep_things::NoteHostAlone();
        return;
    }
    if (CurrentArm() == Arm::EventAlone && g_host == HostPhase::Joined) {
        g_host = HostPhase::Firing;  // the next tick fires the event, with no peer
        UE_LOGI("host-keep: [H] the last client left; the alien sounds are fired with the host alone");
        return;
    }
    if (CurrentArm() == Arm::Off || CurrentArm() == Arm::EventAlone || g_host != HostPhase::Fired) return;
    g_host = HostPhase::Alone;
    g_since = std::chrono::steady_clock::now();
    UE_LOGI("host-keep: [H] the last client left; the next connect snapshot is judged");
}

void NoteCaptured(int) {
    if (CurrentArm() == Arm::Things) host_keep_things::NoteCaptured();
}

void NoteFixtureSent(void* actor, uint32_t id, uint8_t family) {
    if (CurrentArm() != Arm::Fixture || family != fam::kShip) return;
    if (g_host == HostPhase::Spawned) {
        if (actor == g_arrowA) g_idA = id;
        else if (actor == g_arrowB) g_idB = id;
        return;
    }
    if (g_host != HostPhase::Alone || actor != g_arrowB) return;
    PS::Mark(KeptIdName(2).c_str(), std::to_string(id));  // the rejoiner (life 2) reads it beside its copy
    if (id != g_idB) {
        HostSays(Outcome::Fail, "arm %s: the connect snapshot sent the host's warp arrow as fixture %u, which was fixture %u "
                 "before the last client left (the number was given again)", ArmName().c_str(), id, g_idB);
        return;
    }
    UE_LOGI("host-keep: [H] arm %s: the connect snapshot sent the host's warp arrow as fixture %u, the number it kept; the "
            "rejoiner's copy is awaited", ArmName().c_str(), id);
    g_host = HostPhase::Awaiting;
}

void NoteCensusEnd(int slot) {
    if (CurrentArm() != Arm::Fixture || g_host != HostPhase::Alone) return;
    if (!ArrowBLive()) {
        HostSays(Outcome::Invalid, "the warp arrow ended before the rejoin, so the snapshot has nothing to carry");
        return;
    }
    HostSays(Outcome::Fail, "arm %s: the connect snapshot for slot %d ended with the host's warp arrow (fixture %u) not sent",
             ArmName().c_str(), slot, g_idB);
}

void NoteFixtureHeld(uint32_t id, uint8_t family) {
    if (CurrentArm() != Arm::Fixture || family != fam::kShip) return;
    g_copyIds.push_back(id);
}

void NoteEventBegan(const char* row) {
    if (!IsEventArm() || g_host != HostPhase::Spawned || !row || std::strcmp(row, kEventRow) != 0) return;
    if (CurrentArm() == Arm::EventAlone) {
        // It began with no peer: the next client's join snapshot is the next event.
        UE_LOGI("host-keep: [H] arm %s: the host's %s began while alone; the next join snapshot is judged", ArmName().c_str(),
                kEventRow);
        g_host = HostPhase::Alone;
        g_since = std::chrono::steady_clock::now();
        return;
    }
    PS::Mark(kEventBeganSignal, kEventRow);
    UE_LOGI("host-keep: [H] arm %s: the host's %s began and its begin time is held; the last client's leaving is awaited",
            ArmName().c_str(), kEventRow);
    g_host = HostPhase::Fired;
}

void NoteEventSnapshotSent(const char* row, bool known, long long elapsedSec) {
    if (!IsEventArm() || g_host != HostPhase::Alone || !row || std::strcmp(row, kEventRow) != 0) return;
    if (!known) {
        HostSays(Outcome::Fail, "arm %s: the join snapshot of the host's %s carried no begin time (elapsed unknown) although "
                 "it began while the host watched", ArmName().c_str(), kEventRow);
        return;
    }
    UE_LOGI("host-keep: [H] arm %s: the join snapshot of the host's %s carried elapsed %llds; the rejoiner's is awaited",
            ArmName().c_str(), kEventRow, elapsedSec);
    g_host = HostPhase::Awaiting;
}

void NoteJoinSnapshotEnd(int slot) {
    if (!IsEventArm() || g_host != HostPhase::Alone) return;
    HostSays(Outcome::Invalid, "the host's %s was not in flight at slot %d's join snapshot, so it has no begin time to carry",
             kEventRow, slot);
}

void NoteEventSnapshot(const char* row, unsigned elapsedSec) {
    if (!IsEventArm() || LifeOf() != 2 || g_clientDone || !row || std::strcmp(row, kEventRow) != 0) return;
    g_clientDone = true;
    coop::rig_verdict::Say(kTag, elapsedSec >= 1 ? Outcome::Pass : Outcome::Fail,
                           "arm %s: the lone rejoiner's join snapshot of the host's %s carries elapsed %us%s", ArmName().c_str(),
                           kEventRow, elapsedSec, elapsedSec >= 1 ? "" : " (unknown)");
}

}  // namespace coop::dev::host_keep_drill
