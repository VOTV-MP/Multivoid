// coop/interactables/atv_passenger.cpp -- see coop/interactables/atv_passenger.h.
//
// The sit box and the game's own chair sit follow a community proposal (docs/credits.md), taken into the mod's own layering;
// the judgement lives in atv_passenger_judge.cpp. Game thread only.

#include "coop/interactables/atv_passenger.h"

#include "coop/creatures/wisp_grab_hold.h"
#include "coop/dev/atv_seat_arm.h"
#include "coop/interactables/atv_drill_events.h"
#include "coop/interactables/atv_passenger_judge.h"
#include "coop/interactables/atv_passenger_places.h"
#include "coop/interactables/atv_seat_table.h"
#include "coop/interactables/atv_sync_internal.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/local_death_edge.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "l10n/l10n.h"

#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/devices/atv_passenger_seat.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_player_verbs.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <string>

namespace coop::atv_passenger {
namespace {

namespace A = ue_wrap::atv;
namespace E = ue_wrap::engine;
namespace SB = ue_wrap::atv_passenger_seat;
namespace sg = ue_wrap::script_gate;
using coop::net::StringFromWireKey;
using coop::net::WireKeyFromString;

// The game's own `unsit`, from the get-off key, a ragdoll or any other caller; the watch reads the local player's, at its end.
UE_FACT_FN(kRowUnsit, "atv_passenger", L"mainPlayer_C", L"unsit", Declared);
constexpr int kTagUnsit = 0x41505355;   // 'APSU'
// The game's own `sit`, which a chair's use key runs on a seated player: with a seat already taken it moves the player to the
// new one at once, with no `unsit` between. The watch reads the local player's, at its end.
UE_FACT_FN(kRowSit, "atv_passenger", L"mainPlayer_C", L"sit", Declared);
constexpr int kTagSit = 0x41505353;   // 'APSS'

// A request that has had no answer this long is no longer waited for; its answer, if it comes, is given back with a leave.
constexpr uint64_t kAnswerWaitMs = 5000;
constexpr uint8_t kFree = 0xFF;

enum class State : uint8_t { Idle, Asked, Seated };

// This machine's one record. `seat` is the seat asked while Asked and the seat granted while Seated.
struct Record {
    State state = State::Idle;
    std::wstring key;
    uint8_t seat = 0;
    uint8_t reqSeq = 0;
    uint64_t askedMs = 0;
    ue_wrap::CachedObjRef atv;
    ue_wrap::CachedObjRef box;
    int capsuleWas = -1;   // the player's capsule collision before the seat made it query-only; -1 = untouched
};

Record g_rec;
// The seqs of the last leaves this machine sent: their answers are not news. A leave, the next request and that one's leave can
// be in flight together; four cover them, the oldest forgotten first. 0 is no seq.
constexpr int kLeaveSeqs = 4;
uint8_t g_leaveSeqs[kLeaveSeqs] = {};
int g_leaveNext = 0;

void NoteLeaveSeq(uint8_t seq) {
    g_leaveSeqs[g_leaveNext] = seq;
    g_leaveNext = (g_leaveNext + 1) % kLeaveSeqs;
}

bool IsLeaveSeq(uint8_t seq) {
    for (const uint8_t known : g_leaveSeqs)
        if (known != 0 && known == seq) return true;
    return false;
}

// A leave the transport refused, kept until a send takes it; seat 0 = none. No seat is asked while one is owed, so a late
// leave never frees a newer one.
struct Owed {
    std::wstring key;
    uint8_t seat = 0;
    uint8_t seq = 0;   // the number it was first sent with: a leave tried every tick must not run the 1..255 counter around
};
Owed g_owed;

bool g_ownUnsit = false;      // inside this module's own unsit: the unsit row does not read it as the game's leave
bool g_standPending = false;  // the unsit returned at once (the player is held); it is run again at the hold's release
std::atomic<coop::net::Session*> g_session{nullptr};

// The scope of this module's own unsit call.
struct OwnUnsitScope {
    OwnUnsitScope() { g_ownUnsit = true; }
    ~OwnUnsitScope() { g_ownUnsit = false; }
};

// The scope of the host's own leave, which the host judges in-process: the row it clears is not the host's news.
bool g_ownLeave = false;
struct OwnLeaveScope {
    OwnLeaveScope() { g_ownLeave = true; }
    ~OwnLeaveScope() { g_ownLeave = false; }
};

// The seat the seat drill pins for the next request (SetAskForDrill), or 0 for the nearest free one. The drill's thread writes it,
// the game thread reads it at the press.
std::atomic<uint8_t> g_askedForDrill{0};

// The drill's A/B (`atv_seat_drill=capsule_kept`): the capsule is left as the game's sit made it. Read once.
bool CapsuleKept() {
    static const bool kept = coop::dev::atv_seat_arm::Is("capsule_kept");
    return kept;
}

// The drill's red `death_off`: the player's death gives up no seat, by either route -- the death edge or the game's own
// `unsit`, which the death's ragdoll runs while the player's health is already spent. The host's judge reads the same value and
// frees nothing on the death or the fall it sees. `death_leave_off` turns off this machine's half alone, so only the host's own
// sight of the death can free the row. Read once.
bool DeathRouteOff() {
    static const bool off = coop::dev::atv_seat_arm::Is("death_off") || coop::dev::atv_seat_arm::Is("death_leave_off");
    return off;
}

// The local player's health is spent: the game's `kill` runs its ragdoll, and with it the `unsit`, before `dead` is set.
bool LocalDying() {
    float health = 1.f;
    return ue_wrap::vitals::Read(ue_wrap::vitals::Field::Health, &health) && health <= 0.f;
}

// The game's sit welds the player's capsule to the ATV with its physics on. Query-only keeps the capsule's sweeps and takes it
// out of the physics scene, so a rider is not a body the vehicle has to push.
void CapsuleQueryOnly(void* me) {
    if (g_rec.capsuleWas >= 0 || CapsuleKept()) return;
    const int was = E::GetActorRootCollisionEnabled(me);
    if (was != 2 && was != 3) return;
    if (E::SetActorRootCollisionEnabled(me, 1)) g_rec.capsuleWas = was;
}

void RestoreCapsule() {
    if (g_rec.capsuleWas < 0) return;
    void* const me = coop::players::Registry::Get().Local();
    if (me) E::SetActorRootCollisionEnabled(me, static_cast<uint8_t>(g_rec.capsuleWas));
    g_rec.capsuleWas = -1;
}

void DestroyBox() {
    if (g_rec.box.Alive()) E::DestroyActor(g_rec.box.Get());
    g_rec.box.Reset();
}

// The seat is over and the player stands: the capsule is given back, the sit box destroyed, the record cleared.
void ReleaseBody() {
    RestoreCapsule();
    DestroyBox();
    g_standPending = false;
    g_rec = Record{};
}

// This machine tells the host it leaves passenger seat `seat` of `key`. The host clears the row only when this slot owns it,
// so a leave for a row that is not ours is harmless. The host's own player has no connection to itself: its leave is judged in
// this call, the verdict has nothing to say to it, and the row change is this module's own and not news to OnSeatChange. A leave
// the transport refuses is owed, and Tick sends it again under the same `seq` (0: a new one).
void SendLeave(const std::wstring& key, uint8_t seat, uint8_t seq = 0) {
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    coop::net::AtvSeatPayload p{};
    WireKeyFromString(key, p.key);
    p.seat = seat;
    p.action = 0;
    p.seq = seq != 0 ? seq : coop::atv_sync::NextRequestSeq();
    if (s->role() == coop::net::Role::Host) {
        coop::atv_sync::AtvEntry* const e = coop::atv_sync::FindEntryMutable(key);
        if (!e) return;   // the ATV's entry is gone, and its end cleared every row
        OwnLeaveScope scope;
        static_cast<void>(coop::atv_passenger_judge::Judge(*s, 0, p, *e));
    } else {
        if (!s->SendReliable(coop::net::ReliableKind::AtvSeat, &p, sizeof(p))) {
            if (g_owed.seat == 0)
                UE_LOGW("atv_passenger: the leave for seat %u of '%ls' was not sent -- owed", static_cast<unsigned>(seat),
                        key.c_str());
            g_owed = {key, seat, p.seq};
            return;
        }
        NoteLeaveSeq(p.seq);
        g_owed = {};
    }
    coop::atv_drill_events::Note(coop::atv_drill_events::kPassengerLeft, seat, coop::atv_drill_events::KeyTag(key));
}

// Stands the local player up through the game's own unsit, inside this module's scope so the unsit row does not read it as the
// game's leave. Only a player that sits on the record's ATV is stood up: a seat it holds anywhere else is not this module's to
// end. False when it still sits there afterwards: `unsit` returns at once while the player's `held` is set, and only the killer
// wisp's hold sets it.
bool StandUp() {
    void* const me = coop::players::Registry::Get().Local();
    void* const atv = g_rec.atv.Raw();   // compared, never dereferenced: an ATV being destroyed still holds the player
    void* on = nullptr;
    if (!me || !E::ReadMainPlayerSittingOn(me, on) || !on || on != atv) return true;
    {
        OwnUnsitScope scope;
        SB::Unsit(me);
    }
    return !(E::ReadMainPlayerSittingOn(me, on) && on == atv);
}

// The seat is over on this machine: stand up and put the body back, or, while the player is held, wait for the hold's release.
void FinishStand(const char* why) {
    if (StandUp()) {
        ReleaseBody();
        return;
    }
    g_standPending = true;
    UE_LOGI("atv_passenger: the unsit returned at once (%s) -- the player is held; it stands when the hold ends", why);
}

// The one stand-up of a seated rider, whatever ended the seat: the host is told with a leave (unless the host's own table, or
// the session's end, is what ended it), then the player is stood up through the game's own unsit under this module's scope, the
// capsule given back, the box destroyed and the record cleared. No other path stands the local rider up.
void Stand(const char* why, bool tellHost) {
    if (tellHost) SendLeave(g_rec.key, g_rec.seat);
    FinishStand(why);
}

// The record is dropped when its ATV is gone or it waited past the bound for an answer. A seated record is
// not dropped by the clock, and is stood up like any other end of a seat.
void DropStale(uint64_t nowMs) {
    if (g_rec.state == State::Idle) return;
    const bool atvGone = !g_rec.atv.Alive();
    const bool timedOut = g_rec.state == State::Asked && nowMs - g_rec.askedMs > kAnswerWaitMs;
    if (!atvGone && !timedOut) return;
    UE_LOGI("atv_passenger: the record for seat %u of '%ls' is dropped (%s)", static_cast<unsigned>(g_rec.seat),
            g_rec.key.c_str(), atvGone ? "the ATV is gone" : "no answer in time");
    if (g_rec.state == State::Seated) Stand("the record is stale", true);
    else ReleaseBody();
}

// The game's own unsit ended the local player's seat (the get-off key, a ragdoll, any other caller): the host is told, and the
// box and capsule are put back. The unsit is already done, so the stand finds nothing to unsit.
void OnUnsitPost(const sg::Call& c) {
    UE_ASSERT_GAME_THREAD("atv_passenger::OnUnsitPost");
    if (g_ownUnsit || g_rec.state != State::Seated || (DeathRouteOff() && LocalDying())) return;
    DropStale(coop::atv_sync::NowMs());
    if (g_rec.state != State::Seated) return;
    void* const me = coop::players::Registry::Get().Local();
    void* on = nullptr;
    if (!me || c.object != me || !E::ReadMainPlayerSittingOn(me, on) || on) return;
    UE_LOGI("atv_passenger: the game's own unsit ended seat %u of '%ls'", static_cast<unsigned>(g_rec.seat),
            g_rec.key.c_str());
    Stand("the game's own unsit", true);
}

// The game's own sit took the seated player to another seat. The row is given back, the capsule restored and the box
// destroyed; nothing is unsat, since the seat the player is on now is the game's.
void OnSitPost(const sg::Call& c) {
    UE_ASSERT_GAME_THREAD("atv_passenger::OnSitPost");
    if (g_rec.state != State::Seated) return;
    void* const me = coop::players::Registry::Get().Local();
    void* on = nullptr;
    if (!me || c.object != me || !E::ReadMainPlayerSittingOn(me, on) || on == g_rec.atv.Raw()) return;
    UE_LOGI("atv_passenger: the game's own sit moved the player off seat %u of '%ls'", static_cast<unsigned>(g_rec.seat),
            g_rec.key.c_str());
    SendLeave(g_rec.key, g_rec.seat);
    ReleaseBody();
}

// A table change the host's own table drove, or the session's end: the host already knows, so no leave answers it.
bool HostDroveIt(const char* why) {
    return std::strcmp(why, "stamp") == 0 || std::strcmp(why, "entry erased") == 0 || std::strcmp(why, "session end") == 0;
}

// A passenger row's change on this machine that clears this player's own row. The host's stamp and the ATV's destroy are the
// host's own word, but this machine's own index can end the row too (a prune or a successor actor, while the host's table still
// holds it): a seated player stands in every case, and tells the host unless the host's own table is what spoke. The host's
// player reads its own table, so it never tells itself.
void OnSeatChange(const coop::atv_seat_table::Change& c) {
    if (g_ownLeave || c.kind != coop::atv_seat_table::Kind::Passenger || g_rec.state != State::Seated) return;
    const uint8_t local = coop::players::Registry::Get().LocalPeerId();
    if (c.passengerBefore != local || c.passengerAfter == local || *c.key != g_rec.key) return;
    UE_LOGI("atv_passenger: seat %u of '%ls' was cleared on this machine (%s)", static_cast<unsigned>(c.seat), c.key->c_str(), c.why);
    const coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    Stand(c.why, s && s->role() == coop::net::Role::Client && !HostDroveIt(c.why));
}

// The local player died: the seat is given up.
void OnLocalDeath() {
    if (!DeathRouteOff()) Leave("the player died");
}

// The world changed: the player, the box and the capsule went with the old one, so none of them is written to (the capsule's old
// value would land on the new pawn). A rider's row is given back; an asked record's accept, if it comes, matches no request and is
// given back then.
void OnWorldChange() noexcept {
    if (g_rec.state == State::Idle) return;
    const Record was = g_rec;
    g_standPending = false;
    g_rec = Record{};
    UE_LOGI("atv_passenger: the world changed with seat %u of '%ls' %s", static_cast<unsigned>(was.seat), was.key.c_str(),
            was.state == State::Seated ? "taken -- given back" : "asked");
    if (was.state == State::Seated) SendLeave(was.key, was.seat);
}

// The killer wisp's hold on the local player ended: a stand that waited for it runs now.
void OnHeldReleased() {
    if (!g_standPending) return;
    g_standPending = false;
    FinishStand("the hold ended");
}

// The game's own sit refuses an ATV that moves faster than 200 cm/s or lies tipped (its up vector's dot with the world's up at
// 0.5 or below) and says "Cannot sit" (mainPlayer_C::sit). Read on this machine's copy before a request goes out, so a refusal
// the game is certain to make costs the host and every peer nothing: no row, no box, no leave, no body jumping on and off.
constexpr float kSitMaxSpeedCmS = 200.f;
constexpr float kSitMinUpDot = 0.5f;

// Whether the game's sit would refuse `atv` on speed or tilt. An unread vector is no refusal: the host judges, and a sit that
// still fails is given back with a leave.
bool SitWouldRefuse(void* atv) {
    const ue_wrap::FVector v = E::GetActorVelocity(atv);
    if (std::sqrt(v.X * v.X + v.Y * v.Y + v.Z * v.Z) > kSitMaxSpeedCmS) return true;
    const ue_wrap::FVector up = E::GetActorUpVector(atv);
    return (up.X != 0.f || up.Y != 0.f || up.Z != 0.f) && up.Z <= kSitMinUpDot;
}

// Whether the player's pawn is held already: it sits on something, or hangs on another actor. A sit would move a pawn that
// another seat or hold still counts as its own, and that holder's way off would then act on a player sitting here.
bool PawnHeld(void* me) {
    void* on = nullptr;
    void* parent = nullptr;
    return (E::ReadMainPlayerSittingOn(me, on) && on) || (E::GetAttachParentActor(me, parent) && parent);
}

// The free seat on this copy nearest the player's pawn among the three places, or 0 when none reads.
uint8_t NearestFree(void* atv, const uint8_t (&rows)[coop::atv_seat_table::kPassengerSeats]) {
    ue_wrap::FVector root{}, at{}, loc{};
    ue_wrap::FRotator rootRot{}, rot{};
    void* const me = coop::players::Registry::Get().Local();
    const bool placed = me && A::GetRootTransform(atv, root, rootRot) && E::TryGetActorLocation(me, at);
    uint8_t best = 0;
    float bestD2 = 0.f;
    for (uint8_t seat = 1; seat <= coop::atv_seat_table::kPassengerSeats; ++seat) {
        if (rows[seat - 1] != kFree) continue;
        if (!placed) return seat;
        if (!coop::atv_passenger_places::PlaceOf(seat, root, rootRot, loc, rot)) continue;
        const float dx = loc.X - at.X, dy = loc.Y - at.Y, dz = loc.Z - at.Z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (best == 0 || d2 < bestD2) { best = seat; bestD2 = d2; }
    }
    return best;
}

// The host granted `seat`: spawn the sit box at its place and sit. Taken means the player sits on this ATV afterwards. A sit
// that did not take (the game refuses on a moving or tipped ATV, a held object, a blocked trace), and a player knocked down or
// dead since it asked, leave no seat here, and the row the host wrote is given back at once.
void Board(uint8_t seat) {
    void* const atv = g_rec.atv.Get();
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector root{}, loc{};
    ue_wrap::FRotator rootRot{}, rot{};
    const char* failed = nullptr;
    if (!atv || !me || !A::GetRootTransform(atv, root, rootRot) ||
        !coop::atv_passenger_places::PlaceOf(seat, root, rootRot, loc, rot))
        failed = "the ATV or the player does not read";
    // The game's sit has no guard of its own against a ragdoll, so a knock-down or a death between the ask and the accept
    // is read here.
    bool ragdoll = false, dead = false;
    if (!failed && E::ReadMainPlayerRagdollState(me, ragdoll, dead) && (ragdoll || dead)) failed = "the player is down";
    if (!failed && PawnHeld(me)) failed = "the player sits or hangs on something else";
    void* on = nullptr;
    // The seat drill's red `kerfur_kept`: a kerfur beside the ATV stands in the game's reach test.
    static const bool s_redKerfur = coop::dev::atv_seat_arm::Is("kerfur_kept");
    if (!failed) {
        g_rec.box.Set(SB::SpawnSitBox(atv, loc, rot));
        if (!g_rec.box.Alive()) failed = "the sit box was not made";
        else if (!SB::Sit(me, atv, g_rec.box.Get(), !s_redKerfur) || !E::ReadMainPlayerSittingOn(me, on) || on != atv)
            failed = "the game's sit did not take";
    }
    if (failed) {
        UE_LOGW("atv_passenger: seat %u of '%ls' granted but not taken -- %s; leaving it", static_cast<unsigned>(seat),
                g_rec.key.c_str(), failed);
        g_rec.seat = seat;
        Stand("the sit did not take", true);
        return;
    }
    CapsuleQueryOnly(me);
    g_rec.state = State::Seated;
    g_rec.seat = seat;
    UE_LOGI("atv_passenger: seated at seat %u of '%ls'", static_cast<unsigned>(seat), g_rec.key.c_str());
}

}  // namespace

// Every subscription here is idempotent, so a second session's Install adds none; the pump calls it every tick.
void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    coop::atv_seat_table::OnChange(&OnSeatChange);
    coop::local_death_edge::Add(&OnLocalDeath);
    ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChange);
    coop::wisp_grab_hold::SetSelfReleaseListener(&OnHeldReleased);
    // The watches are asked once and a refusal is said once: it is final for this build of the game.
    static bool s_watchesTried = false;
    if (s_watchesTried) return;
    s_watchesTried = true;
    // The seat drill's red `unsit_row_off`: the unsit watch is not registered, so the game's own get-off key is never seen.
    if (!coop::dev::atv_seat_arm::Is("unsit_row_off") && !sg::WatchName(kRowUnsit, kTagUnsit, nullptr, &OnUnsitPost))
        UE_LOGW("atv_passenger: the unsit watch was refused -- the game's own get-off key would not be seen");
    if (!sg::WatchName(kRowSit, kTagSit, nullptr, &OnSitPost))
        UE_LOGW("atv_passenger: the sit watch was refused -- a move to another seat would not be seen");
}

void SetAskForDrill(uint8_t seat) { g_askedForDrill.store(seat >= 1 && seat <= coop::atv_seat_table::kPassengerSeats ? seat : uint8_t{0}); }

bool IsRiderPress() {
    UE_ASSERT_GAME_THREAD("atv_passenger::IsRiderPress");
    if (g_rec.state == State::Idle) return false;
    DropStale(coop::atv_sync::NowMs());
    return g_rec.state != State::Idle;
}

bool TryBoard(void* atv) {
    UE_ASSERT_GAME_THREAD("atv_passenger::TryBoard");
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !atv) return false;
    // Every player asks the same way (MTA's server judges the host's player like any other, CGame.cpp:3079-3365): a client sends
    // its request, the host judges its own in-process, with its own slot, the same tests and the same table write.
    const bool host = s->role() == coop::net::Role::Host;
    if (!host && s->role() != coop::net::Role::Client) return false;
    coop::atv_sync::AtvEntry* const e = coop::atv_sync::FindEntryByActor(atv);
    // A vehicle with no passenger seats is denied as ever.
    if (!e || !coop::atv_passenger_places::HasSeats(atv)) return false;
    DropStale(coop::atv_sync::NowMs());
    // A rider's press never comes here (IsRiderPress). A leave still owed to the host keeps the old row there: denied as ever.
    if (g_rec.state != State::Idle || g_owed.seat != 0) return false;
    if (!host && !coop::net_pump::HasAnnouncedWorldReady()) return false;
    uint8_t rows[coop::atv_seat_table::kPassengerSeats];
    if (!coop::atv_seat_table::PassengerRows(e->key, rows)) return false;
    // No passenger row of this player on any ATV of the index (a stale copy of a row on another ATV counts), and a free row here.
    if (coop::atv_seat_table::PassengerAnywhere(coop::players::Registry::Get().LocalPeerId())) return false;
    bool anyFree = false;
    for (const uint8_t row : rows)
        if (row == kFree) anyFree = true;
    if (!anyFree) return false;
    const uint8_t pinned = g_askedForDrill.load();
    const uint8_t seat = pinned != 0 ? pinned : NearestFree(atv, rows);
    if (seat == 0) return false;
    // The pawn is held already, or the game would refuse the sit: the press is consumed, the refusal said through the
    // message settings, and no request goes out.
    void* const me = coop::players::Registry::Get().Local();
    if ((me && PawnHeld(me)) || SitWouldRefuse(atv)) {
        coop::hint_feed::Say(l10n::T("Cannot sit"), coop::hint_feed::Kind::Refusal);
        return true;
    }
    // The seat drill's red `board_off`: the request names no passenger seat, so the host takes it for a driver's. It is a red
    // of the wire request; the host's own judgement is in-process and has no such request to corrupt.
    static const bool s_redBoard = coop::dev::atv_seat_arm::Is("board_off");
    coop::net::AtvSeatPayload p{};
    WireKeyFromString(e->key, p.key);
    p.seat = s_redBoard && !host ? uint8_t{0} : seat;
    p.action = 1;
    p.seq = coop::atv_sync::NextRequestSeq();
    // The record is set before the request goes: the host's own answer is read right below.
    g_rec = Record{};
    g_rec.state = State::Asked;
    g_rec.key = e->key;
    g_rec.seat = seat;
    g_rec.reqSeq = p.seq;
    g_rec.askedMs = coop::atv_sync::NowMs();
    g_rec.atv.Set(atv);
    UE_LOGI("atv_passenger: asked seat %u of '%ls' (seq %u)", static_cast<unsigned>(seat), e->key.c_str(),
            static_cast<unsigned>(p.seq));
    if (host) {
        OnAnswer(coop::atv_passenger_judge::Judge(*s, 0, p, *e));
    } else if (!s->SendReliable(coop::net::ReliableKind::AtvSeat, &p, sizeof(p))) {
        UE_LOGW("atv_passenger: the request for seat %u of '%ls' was not sent", static_cast<unsigned>(seat), e->key.c_str());
        g_rec = Record{};
        return false;
    }
    return true;
}

void OnAnswer(const coop::net::AtvAnswerPayload& a) {
    UE_ASSERT_GAME_THREAD("atv_passenger::OnAnswer");
    const std::wstring key = StringFromWireKey(a.key);
    const uint8_t seat = a.passengerSeat;
    if (seat < 1 || seat > coop::atv_seat_table::kPassengerSeats) {
        UE_LOGW("atv_passenger: an answer names seat %u (the ATV has %d) -- dropped", static_cast<unsigned>(seat),
                coop::atv_seat_table::kPassengerSeats);
        return;
    }
    DropStale(coop::atv_sync::NowMs());
    const bool mine = g_rec.state == State::Asked && a.seq == g_rec.reqSeq && key == g_rec.key;
    if (!mine) {
        // Our own leave's answer is news to nobody. An accept that is not the record's current request -- the wait ran out, the
        // world changed, a newer request is out -- is a row the host wrote for a body that never sat: it is given back at once
        // with a leave for that seat, whatever the record is doing (the host clears only a row this slot owns). The one
        // exception is an accept for the very seat this record sits in, which is a duplicate of it and must not free it.
        if (IsLeaveSeq(a.seq)) return;
        const bool ownSeat = g_rec.state == State::Seated && key == g_rec.key && seat == g_rec.seat;
        const bool giveBack = a.admitted && !ownSeat;
        UE_LOGI("atv_passenger: the answer for seat %u of '%ls' (seq %u) matches no request -- %s", static_cast<unsigned>(seat),
                key.c_str(), static_cast<unsigned>(a.seq), giveBack ? "given back" : "ignored");
        if (giveBack) SendLeave(key, seat);
        return;
    }
    if (!a.admitted) {
        UE_LOGI("atv_passenger: the host refused seat %u of '%ls' (reason %u)", static_cast<unsigned>(seat), key.c_str(),
                static_cast<unsigned>(a.reason));
        g_rec = Record{};
        return;
    }
    Board(seat);
}

void Tick() {
    if (g_owed.seat == 0) return;
    const Owed owed = g_owed;   // a copy: the send writes the record
    SendLeave(owed.key, owed.seat, owed.seq);
}

void Leave(const char* why) {
    UE_ASSERT_GAME_THREAD("atv_passenger::Leave");
    if (g_rec.state == State::Idle) return;
    if (g_rec.state == State::Asked) {
        // The request is withdrawn; its accept, if it still comes, matches no request and is given back.
        g_rec = Record{};
        return;
    }
    UE_LOGI("atv_passenger: leaving seat %u of '%ls' (%s)", static_cast<unsigned>(g_rec.seat), g_rec.key.c_str(), why);
    Stand(why, true);
}

void Throw(const std::wstring& key, const ue_wrap::FVector& vel) {
    UE_ASSERT_GAME_THREAD("atv_passenger::Throw");
    if (g_rec.state != State::Seated || key != g_rec.key) return;
    void* const me = coop::players::Registry::Get().Local();
    const uint8_t seat = g_rec.seat;
    const bool ran = me && E::InvokePunch(me, vel, vel, L"head", 0.f, ue_wrap::FVector{});
    const bool off = g_rec.state != State::Seated;   // the punch's ragdoll ran the unsit inside the call
    UE_LOGI("atv_passenger: '%ls' threw this player off seat %u at %.0f cm/s (ran=%d off=%d)", key.c_str(),
            static_cast<unsigned>(seat), std::sqrt(vel.X * vel.X + vel.Y * vel.Y + vel.Z * vel.Z), ran ? 1 : 0, off ? 1 : 0);
    coop::atv_drill_events::Note(coop::atv_drill_events::kThrown, seat, coop::atv_drill_events::KeyTag(key), off ? 1 : 0,
                                 std::sqrt(vel.X * vel.X + vel.Y * vel.Y + vel.Z * vel.Z));
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    UE_ASSERT_GAME_THREAD("atv_passenger::OnDisconnect");
    // The host lives on, and its own rider with it.
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) return;
    // The session is over: nobody is told, and the record ends even while the player is held.
    if (g_rec.state == State::Seated) Stand("the session ended", false);
    ReleaseBody();
    for (uint8_t& known : g_leaveSeqs) known = 0;
    g_leaveNext = 0;
    g_owed = {};
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::atv_passenger
