// coop/props/prop_drive_host.cpp -- see coop/props/prop_drive_host.h.

#include "coop/props/hung_props.h"  // a feeder: the props that hang
#include "coop/props/body_push.h"
#include "coop/props/prop_drive_host.h"

#include "coop/config/config.h"
#include "coop/dev/end_trace.h"                // NoteOpenRow: a dev line for each open row
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/throw_bounds.h"
#include "coop/player/hand_item.h"            // IsHandAxisActor: the hotbar hand and its mirrors
#include "coop/player/local_streams.h"        // LastHeldActor: this player's grab slot
#include "coop/props/active_drive.h"          // NowMs
#include "coop/props/constraint_ties.h"       // EndsBesidePlayer: whether a cable can draw a still prop on
#include "coop/props/part_wake.h"             // Pump: a part of the computer that woke by itself
#include "coop/props/prop_drive_join.h"       // Owe, Tick: the props a constraint ties to a driven one
#include "coop/props/prop_drive_rules.h"      // the epsilons and the rest rule both authors share
#include "coop/props/prop_drive_stream.h"     // Pump: the apply tick that follows the publish
#include "coop/props/prop_element_tracker.h"  // GetPropElementIdForActor
#include "coop/props/prop_syncer.h"           // Pump: the role and a client's rows; OnDisconnect
#include "coop/props/prop_syncer_host.h"      // Pump: admit a client's rows; OnDisconnect
#include "coop/props/ride_claim.h"
#include "coop/props/prop_wire_parity.h"      // PhysFlagsOf: the flags the end edge carries
#include "coop/props/remote_prop.h"           // IsActorUnderAnyDrive: a peer's held-prop stream
#include "prop_drive_rows.h"                  // co-located private header (src tree, not include/)
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"   // IsActorRootBodyAtRest: the engine's own sleep

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::prop_drive_host {
namespace {

namespace E  = ue_wrap::engine;
namespace PR = ue_wrap::prop;
namespace R  = ue_wrap::reflection;

using coop::prop_drive_rules::kRestMs;
using coop::prop_drive_rules::kRestProbeMs;
using coop::prop_drive_rules::kRestVelCmS;

std::deque<Driven>  g_driven;   // game thread only; a deque, so a row opened mid-pass moves none (Rows)
size_t              g_turn = 0; // where the next tick's publishing starts, so no prop waits forever
uint64_t            g_coastRefused = 0;   // the coasts refused past the cap this session (CoastCapReached)
// The claim generation is PER PROP: the receiver's closed-generation gate is keyed by eid and
// compares in a signed 8-bit window, so a counter shared by every prop would read a re-claim as
// older than the closed one after enough claims of other props in between. Outlives the row.
std::unordered_map<uint32_t, uint8_t> g_genByEid;

constexpr size_t kTiesAsked = 32;   // past this many partners the index says so in the log

Driven* Find(void* actor) {
    for (Driven& d : g_driven)
        if (!d.dead && d.ref.Raw() == actor) return &d;
    return nullptr;
}

bool Moved(const Driven& d, const ue_wrap::FVector& loc, const ue_wrap::FRotator& rot) {
    if (!d.everSent || d.resend) return true;
    return coop::prop_drive_rules::MovedPastEps(loc, rot, d.sentLoc, d.sentRot);
}

EndListener g_endListener = nullptr;   // [dev] a drill's, told at each close that sends the clients a final pose

// [dev] The last cause each prop's row was opened with, kept after the row closes: a ring of the newest props, the oldest
// overwritten, kMaxCoasting of them. A prop that opens again takes its entry over. A world event's rows, which that bound
// does not count, can push the older entries out.
struct OpenedBy {
    uint32_t   eid   = 0;   // 0 is no prop (Open refuses element id 0)
    CoastCause cause = CoastCause::Verb;
};
OpenedBy g_openedBy[coop::prop_drive_rules::kMaxCoasting];
size_t   g_openedNext = 0;   // the entry the next new prop takes

void NoteOpenedBy(uint32_t eid, CoastCause cause) {
    for (OpenedBy& o : g_openedBy)
        if (o.eid == eid) { o.cause = cause; return; }
    g_openedBy[g_openedNext] = OpenedBy{eid, cause};
    g_openedNext = (g_openedNext + 1) % coop::prop_drive_rules::kMaxCoasting;
}

void SendEnd(coop::net::Session& s, const Driven& d, void* actor, const ue_wrap::FVector& loc,
             const ue_wrap::FRotator& rot, const char* why) {
    float lin = 0.f;
    const coop::net::PropDriveEndPayload p = EndFromBody(actor, d.eid, d.gen, loc, rot, &lin);
    s.SendReliable(coop::net::ReliableKind::PropDriveEnd, &p, sizeof(p));
    UE_LOGI("[PROP-DRIVE] HOST END eid=%u gen=%u %s -> (%.1f,%.1f,%.1f) |v|=%.1f cm/s flags=0x%02x",
            d.eid, static_cast<unsigned>(d.gen), why, loc.X, loc.Y, loc.Z, lin,
            static_cast<unsigned>(p.physFlags));
    NoteEndSent(d.eid, d.gen);
}

// A client row's turn: the last pose admitted from its syncer goes out at the row's generation when it is new
// (or a joiner needs it again), as a host-authored row's would; the host's copy is never read. 1 when the pose
// joined the queue (the next tick's pass starts behind the last of those), else 0.
size_t PublishAdmitted(coop::net::Session& s, Driven& d) {
    if (!d.admittedEver || !(d.freshAdmit || d.resend)) return 0;
    // The developer red arm of the prop syncer drill: an admitted row is applied to the host's copy (at admission)
    // and never re-published, so the drill's observer must fail. The End still goes. Resolved once.
    static const bool s_redNoRelay =
        coop::config::ResolveEnum(coop::config_registry::rows::prop_syncer_red) == "no_relay";
    if (s_redNoRelay) {
        d.freshAdmit = false;
        d.resend     = false;
        return 0;
    }
    const coop::net::PoseTurn turn = s.PropDrivePoseTurn(d.eid);
    if (turn == coop::net::PoseTurn::Wait) return 0;   // the pose waiting in the queue is refreshed on a later tick
    coop::net::PropDriveRow pp{};
    pp.key       = d.key;
    pp.elementId = d.eid;
    pp.ctx       = d.gen;
    pp.x = d.admitLoc.X; pp.y = d.admitLoc.Y; pp.z = d.admitLoc.Z;
    pp.pitch = ue_wrap::NormalizeAxis(d.admitRot.Pitch);
    pp.yaw   = ue_wrap::NormalizeAxis(d.admitRot.Yaw);
    pp.roll  = ue_wrap::NormalizeAxis(d.admitRot.Roll);
    pp.vel[0] = d.admitVel.X; pp.vel[1] = d.admitVel.Y; pp.vel[2] = d.admitVel.Z;
    pp.sendTimeMs = d.admitSendMs;
    // A broadcast, the syncer included: MTA relays the accepted sync to every joined player but its source
    // (CUnoccupiedVehicleSync.cpp:472). The pose batch is one shared datagram per tick, so the source is not left out
    // here; its client skips the echo (prop_syncer::SkipsHostPose). The End is sent to the others alone.
    s.PublishPropDrivePose(pp);
    d.freshAdmit = false;
    d.resend     = false;
    return turn == coop::net::PoseTurn::Join ? 1 : 0;
}

// A joined row's leader, by the element id the row stored, is in a hand now (this host's, or a client's by its hold).
bool LeaderInAHand(const Driven& d) {
    if (d.leaderEid == 0u) return false;
    void* leader = coop::remote_prop::ResolveLiveActorByEid(d.leaderEid);
    return leader && InAHand(leader);
}

// A pried body may start to move later, and a woken computer part would be opened again at its next read: both keep their
// row until the body sleeps.
bool KeptOnSleep(CoastCause cause) {
    return cause == CoastCause::Pried || cause == CoastCause::Woken;
}

// The End of a tied prop's coast says that a tie held its row to the sleep rule.
void SayTied(const Driven& d, void* actor) {
    void* tied[kTiesAsked];
    const size_t ties = coop::constraint_ties::TiesOf(actor, tied, kTiesAsked);
    if (ties)
        UE_LOGI("[PROP-DRIVE] HOST eid=%u gen=%u is tied to %zu: its row ends on its sleep alone", d.eid,
                static_cast<unsigned>(d.gen), ties);
}

// How a coast's cause reads in the open row's log line. A joined row's own reason already names it (`joined eid=<leader>`).
const char* CauseSuffix(CoastCause cause) {
    switch (cause) {
    case CoastCause::LetGo:    return ", let-go";
    case CoastCause::BodyPush: return ", body push";
    case CoastCause::Joined:   return "";
    case CoastCause::Pried:    return ", pried";
    case CoastCause::Woken:    return ", woken";
    case CoastCause::Event:    return ", event";
    case CoastCause::Verb:     break;
    }
    return ", verb";
}

// A new row for `actor` when the channel can carry it: a keyed prop with a host element id, in no
// hand, of a class peers hold. Null otherwise. `claimed` false opens it coasting. `syncer` 0 is a host
// verb's row, n a client slot's grant.
Driven* Open(void* actor, bool claimed, const char* why, uint8_t syncer = 0, CoastCause cause = CoastCause::Verb) {
    if (!PR::IsDescendantOfProp(actor)) return nullptr;
    if (InAHand(actor)) return nullptr;   // the held-prop lane owns a prop in a hand
    const coop::element::ElementId eid = coop::prop_element_tracker::GetPropElementIdForActor(actor);
    if (eid == coop::element::kInvalidId || eid == 0u) {
        // A feeder asks again every pass while the tie holds, so the line is per actor, not per pass.
        static void* sRefusedSaid = nullptr;
        if (actor != sRefusedSaid) {
            sRefusedSaid = actor;
            UE_LOGW("[PROP-DRIVE] HOST refused: actor %p has no host element id (%s)", actor, why);
        }
        return nullptr;
    }
    Driven d;
    d.ref.Set(actor);
    d.eid = static_cast<uint32_t>(eid);
    d.claimed = claimed;
    d.syncer = syncer;
    d.cause = cause;
    d.toSleep = KeptOnSleep(cause);
    const std::wstring keyW = PR::GetInteractableKeyString(actor);
    d.key.len = 0;
    for (size_t i = 0; i < keyW.size() && i < sizeof(d.key.data); ++i)
        d.key.data[d.key.len++] = static_cast<char>(keyW[i]);
    d.gen = BumpGen(d.eid);
    d.openMs = d.lastMoveMs = coop::active_drive::NowMs();
    NoteOpenedBy(d.eid, cause);
    g_driven.push_back(std::move(d));
    UE_LOGI("[PROP-DRIVE] HOST %s eid=%u gen=%u key='%ls' (%s%s) -- %zu driven",
            syncer ? "GRANT" : (claimed ? "CLAIM" : "COAST"), g_driven.back().eid,
            static_cast<unsigned>(g_driven.back().gen), keyW.c_str(), why,
            claimed || syncer ? "" : CauseSuffix(cause), g_driven.size());
    // A prop the constraints tie to this one is owed a row of its own, whatever opened this one; a row the join itself
    // opened owes nothing, since the walk already reached everything tied to it.
    if (cause != CoastCause::Joined) coop::prop_drive_join::Owe(actor, why);
    return &g_driven.back();
}

}  // namespace

Driven* FindByEid(uint32_t eid) {
    for (Driven& d : g_driven)
        if (!d.dead && d.eid == eid) return &d;
    return nullptr;
}

uint8_t BumpGen(uint32_t eid) {
    uint8_t& gen = g_genByEid[eid];
    if (++gen == 0) ++gen;   // 0 is the stream's "no generation"
    return gen;
}

coop::net::PropDriveEndPayload EndFromBody(void* actor, uint32_t eid, uint8_t gen, const ue_wrap::FVector& loc,
                                           const ue_wrap::FRotator& rot, float* speedCmS) {
    coop::net::PropDriveEndPayload p{};
    p.eid = eid;
    p.gen = gen;
    // This peer's own flags at this instant: the receiver restores the same parity the join's
    // converge applies, rather than guessing that a simulating prop is what it took off.
    p.physFlags = coop::prop_wire_parity::PhysFlagsOf(actor);
    p.x = loc.X; p.y = loc.Y; p.z = loc.Z;
    p.pitch = ue_wrap::NormalizeAxis(rot.Pitch);
    p.yaw   = ue_wrap::NormalizeAxis(rot.Yaw);
    p.roll  = ue_wrap::NormalizeAxis(rot.Roll);
    // The body's velocity at this instant. At rest it is noise below kRestVelCmS and goes out as
    // zero, so no receiver wakes a resting body by writing a velocity into it. MTA's syncer
    // (CUnoccupiedVehicleSync.cpp, bSyncVelocity) streams a velocity in every packet it moved in; a drive's rows carry
    // the copy's velocity too (PropDriveRow), and this End carries the body's angular velocity as well, which no row does.
    const PR::VelocityState v = PR::GetPhysicsVelocity(actor);
    const float lin = std::sqrt(v.linearCmS.X * v.linearCmS.X + v.linearCmS.Y * v.linearCmS.Y +
                                v.linearCmS.Z * v.linearCmS.Z);
    if (v.ok && lin >= kRestVelCmS) {
        p.linVelX = v.linearCmS.X;   p.linVelY = v.linearCmS.Y;   p.linVelZ = v.linearCmS.Z;
        p.angVelX = v.angularDegS.X; p.angVelY = v.angularDegS.Y; p.angVelZ = v.angularDegS.Z;
    }
    if (speedCmS) *speedCmS = v.ok ? lin : 0.f;
    return p;
}

Driven* OpenClientRow(void* actor, uint8_t slot, const char* why) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::OpenClientRow");
    if (!actor || slot == 0) return nullptr;
    Driven* d = Open(actor, /*claimed=*/true, why ? why : "", slot);
    if (d) d->admitMs = d->lastMoveMs;   // the silence clock starts at the grant
    return d;
}

Driven* ElectClientRow(void* actor, uint8_t slot, const char* why) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::ElectClientRow");
    if (!actor || slot == 0) return nullptr;
    Driven* d = Find(actor);
    if (!d) return OpenClientRow(actor, slot, why);
    if (InAHand(actor)) return nullptr;   // the held-prop lane owns a prop in a hand, as at Open
    // A host verb's row wins, as at OnClaim (a verb or push in flight is MTA's persistent syncer); the thrown prop
    // stays the host's. A host row that only coasts (no verb's claim) does not: a throw or a swing into a moving prop
    // is a player moving a moving prop, and takes it. Another client's row is stopped first, as MTA's OverrideSyncer calls StopSync on the old syncer
    // (CUnoccupiedVehicleSync.cpp:74): that client is told Revoked and stops streaming.
    if (d->syncer == 0 && d->claimed) return nullptr;
    if (d->syncer != 0 && d->syncer != slot) coop::prop_syncer_host::EndClientRow(*d, coop::prop_syncer_host::Ending::HostVerb);
    const uint64_t now = coop::active_drive::NowMs();
    d->syncer       = slot;
    d->claimed      = true;
    d->gen          = BumpGen(d->eid);
    d->everSent     = false;
    d->resend       = false;
    d->unreadSaid   = false;
    d->openMs       = now;
    d->lastMoveMs   = now;
    d->nextProbeMs  = 0;
    d->admittedEver = false;
    d->freshAdmit   = false;
    d->admitMs      = now;   // the silence clock starts at the grant
    d->admitSendMs  = 0;
    d->admitVel     = ue_wrap::FVector{};
    d->claimSeq     = 0;
    d->bodyPush     = false;
    d->streamBucket.Reset();
    UE_LOGI("[PROP-DRIVE] HOST GRANT eid=%u gen=%u (%s) -- the host row on it becomes slot %u's", d->eid,
            static_cast<unsigned>(d->gen), why ? why : "", static_cast<unsigned>(slot));
    return d;
}

void CoastAfterClientEnd(void* actor) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::CoastAfterClientEnd");
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::client_end_coast_off);   // the red arm
    static const char kWhy[] = "a client's rest End";
    if (s_off || !actor || CoastCapReached(actor, kWhy)) return;
    Coast(actor, kWhy);
}

void EraseRow(Driven& row) {
    row.dead = true;   // Tick's sweep erases it; every reader skips a dead row
}

std::deque<Driven>& Rows() {
    return g_driven;
}

bool InAHand(void* actor) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::InAHand");
    return actor == coop::local_streams::LastHeldActor() ||
           coop::remote_prop::IsActorUnderAnyDrive(actor) ||
           coop::hand_item::IsHandAxisActor(actor);
}

void Claim(void* actor, const char* reason, CoastCause cause) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::Claim");
    if (!actor) return;
    const char* why = reason ? reason : "";
    if (Driven* d = Find(actor)) {
        // An event takes over a row that coasts or that a client syncs, and its cause goes with it; a row another verb
        // holds stays that verb's, and one a verb claims in the event becomes the verb's: the event's end leaves it held.
        if (cause == CoastCause::Event ? d->syncer != 0 || !d->claimed : d->cause == CoastCause::Event) d->cause = cause;
        // A host verb on a prop a client syncs: the verb wins and the row becomes the host's (MTA's persistent
        // OverrideSyncer, CUnoccupiedVehicleSync.cpp:59-82, .h:37-38).
        if (d->syncer != 0) coop::prop_syncer_host::EndClientRow(*d, coop::prop_syncer_host::Ending::HostVerb);
        if (!d->claimed) {
            d->claimed     = true;   // a re-claim while coasting: the stream simply continues
            d->nextProbeMs = 0;
            UE_LOGI("[PROP-DRIVE] HOST re-claim eid=%u (%s)", d->eid, why);
        }
        return;
    }
    Open(actor, /*claimed=*/true, why, /*syncer=*/0, cause);
}

bool Coast(void* actor, const char* reason, CoastCause cause) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::Coast");
    if (!actor) return false;
    if (Driven* d = Find(actor)) {
        // A body's push opens a row and touches none: the row that stands (a let-go's, a verb's, a client's) is the prop's
        // one source, and a prop that still moves re-times its own row at each read.
        if (cause == CoastCause::BodyPush) return false;
        // A push on a prop a client syncs: the row becomes the host's, coasting from the client's last pose (the
        // same override as Claim's).
        if (d->syncer != 0) {
            coop::prop_syncer_host::EndClientRow(*d, coop::prop_syncer_host::Ending::HostVerb);
            d->claimed = false;
        }
        if (KeptOnSleep(cause)) {
            d->toSleep = true;   // a pry's break on a standing row keeps it on the sleep rule
            // The event holds the row and lets go only its own: the row stays the event's until then.
            if (!d->claimed || d->cause != CoastCause::Event) d->cause = cause;
        }
        // A claimed prop stays its verb's; either way the push starts its rest clock again and it is
        // read every tick.
        d->nextProbeMs = 0;
        d->lastMoveMs = coop::active_drive::NowMs();
        return true;
    }
    return Open(actor, /*claimed=*/false, reason ? reason : "", /*syncer=*/0, cause) != nullptr;
}

bool CoastJoined(void* actor, uint32_t leaderEid, bool overCap, const char* why) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::CoastJoined");
    if (!actor || Find(actor)) return false;   // a prop with a row keeps its row: the join never takes one over
    if (!overCap && !JoinSlotFree()) return false;
    char reason[96];
    std::snprintf(reason, sizeof(reason), "joined eid=%u, %s", static_cast<unsigned>(leaderEid), why ? why : "");
    Driven* d = Open(actor, /*claimed=*/false, reason, /*syncer=*/0, CoastCause::Joined);
    if (d) d->leaderEid = leaderEid;
    return d != nullptr;
}

bool JoinSlotFree() {
    UE_ASSERT_GAME_THREAD("prop_drive_host::JoinSlotFree");
    // The constraint-join drill's knob (constraint_join_drill_cap): above 0 it is the join's cap, so a short chain reaches it.
    static const long s_drillCap = coop::config::ResolveInt(coop::config_registry::rows::constraint_join_drill_cap);
    const size_t cap = s_drillCap > 0 ? static_cast<size_t>(s_drillCap)
                                      : coop::prop_drive_rules::kMaxCoasting - coop::prop_drive_rules::kCoastPushReserve;
    return CoastingCount() < cap;
}

// The red arm: a still row says its pose once.
static bool StillAgainOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::still_again_off);
    return off;
}

bool BodyAsleepForEnd(void* actor) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::BodyAsleepForEnd");
    const int awake = E::ReadActorRootBodyAwake(actor);
    if (awake == 0) return true;
    if (awake > 0) return false;
    static uint64_t sUnread = 0;
    static std::vector<std::wstring> sSaid;
    ++sUnread;
    const std::wstring cls = R::ClassNameOf(actor);
    if (std::find(sSaid.begin(), sSaid.end(), cls) == sSaid.end()) {
        sSaid.push_back(cls);
        UE_LOGI("prop_drive_host: %ls rest by still-time: the body's sleep could not be read (#%llu)", cls.c_str(),
                static_cast<unsigned long long>(sUnread));
    }
    return true;
}

bool EndsBesidePlayer(void* actor, const ue_wrap::FVector& at) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::EndsBesidePlayer");
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::still_end_off);   // the red arm
    if (s_off) return false;
    void* tied[kTiesAsked];
    return coop::constraint_ties::TiesOf(actor, tied, kTiesAsked) == 0 && coop::props::body_push::PlayerBeside(actor, at);
}

bool IsDriven(void* actor) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::IsDriven");
    return actor && Find(actor) != nullptr;
}

void SetEndListener(EndListener fn) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::SetEndListener");
    g_endListener = fn;
}

void NoteEndSent(uint32_t eid, uint32_t gen) {
    // First: a row's End is the island's announced rest, so the members its leader still owes are served before any
    // listener reads the table. It may open rows; the table keeps every row where it stands (Rows).
    coop::prop_drive_join::OnRowEnded(eid);
    if (g_endListener) g_endListener(eid, gen);
}

bool OpenCoastCause(uint32_t eid, CoastCause& out) {
    const Driven* d = FindByEid(eid);
    if (!d || d->syncer != 0 || d->claimed) return false;
    out = d->cause;
    return true;
}

uint64_t CoastRestSince(uint32_t eid) {
    const Driven* d = FindByEid(eid);
    return d && d->syncer == 0 && !d->claimed ? d->lastMoveMs : 0;
}

bool LastOpenCause(uint32_t eid, CoastCause& out) {
    if (eid == 0u) return false;
    for (const OpenedBy& o : g_openedBy) {
        if (o.eid != eid) continue;
        out = o.cause;
        return true;
    }
    return false;
}

bool CoastCapReached(void* actor, const char* reason, bool birth) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::CoastCapReached");
    const size_t cap = birth ? coop::prop_drive_rules::kMaxCoasting - coop::prop_drive_rules::kCoastPushReserve
                             : coop::prop_drive_rules::kMaxCoasting;
    if (CoastingCount() < cap) return false;
    if (actor && Find(actor)) return false;   // already driven: a coast only re-times its row, it opens no new one
    // Said for the first three refusals and at each doubling after, like the session's other counters: a pile past the
    // cap would otherwise print a line per prop.
    const uint64_t n = ++g_coastRefused;
    if (n > 3 && (n & (n - 1)) != 0) return true;
    const std::wstring keyW = actor ? PR::GetInteractableKeyString(actor) : std::wstring();
    std::string key;
    for (const wchar_t c : keyW) key.push_back(static_cast<char>(c));
    UE_LOGI("prop_drive_host: coast refused past kMaxCoasting (%zu) for '%s' -- %s; refused %llu this session",
            cap, key.c_str(), reason ? reason : "",
            static_cast<unsigned long long>(n));
    return true;
}

void CoastLetGo(void* actor, const char* reason, CoastCause cause) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::CoastLetGo");
    namespace pf = coop::net::propspawn_flags;
    // The coast drill's red arm: no let-go is flown, so each peer's copy falls by its own physics. Resolved once.
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::coast_letgo_off);
    if (s_off) return;
    if (!actor) return;
    // The same refusals as a falling birth: no id means no peer holds a copy, and a body at rest, frozen, static or
    // asleep has nothing to fly. Said by neither, since a let-go is the commonest thing a hand does; the cap is asked
    // last, so a prop that would not coast anyway is never counted as refused by it.
    if (coop::prop_element_tracker::GetPropElementIdForActor(actor) == coop::element::kInvalidId) return;
    if (!(coop::prop_wire_parity::PhysFlagsOf(actor) & pf::kSimulatePhysics)) return;
    if (CoastCapReached(actor, reason ? reason : "release")) return;
    Coast(actor, reason ? reason : "release", cause);
}

void OverrideClientSyncer(void* actor, const char* reason) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::OverrideClientSyncer");
    const Driven* d = actor ? Find(actor) : nullptr;
    if (d && d->syncer != 0) Coast(actor, reason);
}

uint8_t ClientSyncerOf(uint32_t eid) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::ClientSyncerOf");
    const Driven* d = FindByEid(eid);
    return d ? d->syncer : 0;
}

bool ClientRowElected(uint32_t eid) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::ClientRowElected");
    const Driven* d = FindByEid(eid);
    return d && d->syncer != 0 && d->elected;
}

size_t CoastingCount() {
    size_t n = 0;
    for (const Driven& d : g_driven)
        if (!d.claimed && !d.dead && d.cause != CoastCause::Event) ++n;
    return n;
}

void RowsOfCause(CoastCause cause, size_t& claimed, size_t& coasting) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::RowsOfCause");
    claimed = coasting = 0;
    for (const Driven& d : g_driven)
        if (!d.dead && d.syncer == 0 && d.cause == cause) ++(d.claimed ? claimed : coasting);
}

DriveContext ContextOf(void* actor, uint32_t eid) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::ContextOf");
    DriveContext c;
    const auto it = g_genByEid.find(eid);   // find, never operator[]: a read inserts nothing
    if (it != g_genByEid.end()) c.gen = it->second;
    c.open = actor && Find(actor) != nullptr;
    return c;
}

void Release(void* actor, CoastCause cause) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::Release");
    Driven* d = Find(actor);
    if (!d || !d->claimed || d->syncer != 0) return;   // a client's row is not this verb's to let go
    if (cause == CoastCause::Event && d->cause != cause) return;   // nor is a verb's row the event's
    d->claimed     = false;
    d->lastMoveMs  = coop::active_drive::NowMs();   // the rest clock starts now
    d->nextProbeMs = 0;                              // and the probe goes back to per tick
    UE_LOGI("[PROP-DRIVE] HOST release eid=%u -- coasting until it rests", d->eid);
}

void OnPeerWorldReady() {
    UE_ASSERT_GAME_THREAD("prop_drive_host::OnPeerWorldReady");
    coop::hung_props::OnPeerWorldReady();   // the joiner's copies of what hangs are awake: each gets a row from the next tick
    if (g_driven.empty()) return;
    // Every driven prop's pose goes out again on the next tick, resting ones included, so the
    // joiner parks them where the other peers already have them. MTA's ResyncForPlayer
    // (reference/mtasa-blue/Server/mods/deathmatch/logic/CUnoccupiedVehicleSync.cpp) sends its
    // unoccupied vehicles, resting ones included, reliably and to that player alone, when it enters
    // a dimension; ours rides the unreliable broadcast stream once per join, so the others receive a
    // pose they already hold, and a joiner that loses the datagram of a prop at rest takes it when the
    // row says its pose again (kStillAgainMs).
    for (Driven& d : g_driven) {
        d.resend      = true;
        d.nextProbeMs = 0;
    }
    UE_LOGI("[PROP-DRIVE] HOST world-ready re-send armed for %zu driven prop(s)", g_driven.size());
}

// Per host tick: see Pump.
static void Tick(coop::net::Session& s) {
    UE_ASSERT_GAME_THREAD("prop_drive_host::Tick");
    // First, before the empty-table return: a join is what fills the table, and its rows open before this tick reads any.
    coop::prop_drive_join::Tick();
    if (g_driven.empty()) return;
    const uint64_t now = coop::active_drive::NowMs();
    static uint32_t sPublished = 0;
    // Publishing starts behind the last row that joined the queue, wherever it stood: with more driven props than one send
    // carries, every row that has something to say is asked once before any is asked again.
    const size_t n = g_driven.size();
    size_t next = 0;   // from g_turn, past the last row that joined
    for (size_t k = 0; k < n; ++k) {
        Driven& d = g_driven[(g_turn + k) % n];
        if (d.dead) continue;   // closed since the last sweep by a client row's ending
        void* actor = d.ref.Get();
        if (!actor) {
            // The destroy crossed on its own seam; a receiver drops a drive whose actor died.
            UE_LOGI("[PROP-DRIVE] HOST eid=%u died -- dropped", d.eid);
            if (d.syncer != 0) coop::prop_syncer_host::EndClientRow(d, coop::prop_syncer_host::Ending::Died);
            d.dead = true;
            continue;
        }
        if (InAHand(actor)) {
            if (d.syncer != 0) {   // a client's row: the ending releases the copy and tells the syncer
                coop::prop_syncer_host::EndClientRow(d, coop::prop_syncer_host::Ending::Hand);
                continue;
            }
            // A hand took it: the held-prop lane streams it from here and its release hands the
            // velocity back. The end edge closes this stream's generation first, whatever the
            // prop's turn in the queue.
            // A failed read ends at the last pose the receivers have; with none sent there is nothing to end.
            ue_wrap::FVector endLoc{};
            ue_wrap::FRotator endRot{};
            if (E::TryGetActorLocation(actor, endLoc) && E::TryGetActorRotation(actor, endRot))
                SendEnd(s, d, actor, endLoc, endRot, "taken by a hand");
            else if (d.everSent)
                SendEnd(s, d, actor, d.sentLoc, d.sentRot, "taken by a hand");
            d.dead = true;
            continue;
        }
        if (d.syncer != 0) {   // a client's row ends by its own rules (prop_syncer_host), never by the rest clock
            // A thrown prop's thrower that falls silent mid-flight is replaced at once, as MTA moves a silent unoccupied
            // syncer on its pulse (CUnoccupiedVehicleSync.cpp:171-260); a claim's row keeps the pass's 5 s rule.
            const float v2 = d.admitVel.X * d.admitVel.X + d.admitVel.Y * d.admitVel.Y + d.admitVel.Z * d.admitVel.Z;
            const float rest = coop::net::throw_bounds::kThrowRestCmS;
            if (d.elected && d.admittedEver && v2 > rest * rest &&
                now - d.admitMs >= coop::net::throw_bounds::kThrowSilenceMs) {
                coop::prop_syncer_host::EndClientRow(d, coop::prop_syncer_host::Ending::Silence);
                continue;
            }
            if (PublishAdmitted(s, d)) next = k + 1;
            continue;
        }
        coop::dev::end_trace::NoteOpenRow("HOST", d.eid, d.gen, actor);   // a latched bool read when off
        if (now < d.nextProbeMs) continue;   // resting: read at the slow cadence
        // A pose read before its turn would be overwritten before any send.
        const coop::net::PoseTurn turn = s.PropDrivePoseTurn(d.eid);
        if (turn == coop::net::PoseTurn::Wait) continue;
        // A failed read is a dispatch that faulted, which the next tick repeats: nothing is seen to
        // move, so the rest clock runs as for a prop at rest -- a claimed row drops to the slow cadence
        // and a coasting one ends at the last pose it sent. Ending a claimed row here would not hold:
        // the claim lane's next pass re-opens it.
        ue_wrap::FVector loc{};
        ue_wrap::FRotator rot{};
        const bool poseRead = E::TryGetActorLocation(actor, loc) && E::TryGetActorRotation(actor, rot);
        if (!poseRead && !d.unreadSaid) {
            d.unreadSaid = true;
            UE_LOGW("[PROP-DRIVE] HOST eid=%u -- its location or rotation could not be read; it streams nothing and "
                    "rests", d.eid);
        }
        const bool moved = poseRead && Moved(d, loc, rot);
        const uint64_t stillMs = d.cause == CoastCause::Event ? coop::prop_drive_rules::kEventStillAgainMs
                                                              : coop::prop_drive_rules::kStillAgainMs;
        if (moved || (poseRead && now - d.sentMs >= stillMs && !StillAgainOff())) {
            coop::net::PropDriveRow pp{};
            pp.key       = d.key;
            pp.elementId = d.eid;
            pp.ctx       = d.gen;
            pp.x = loc.X; pp.y = loc.Y; pp.z = loc.Z;
            pp.pitch = ue_wrap::NormalizeAxis(rot.Pitch);
            pp.yaw   = ue_wrap::NormalizeAxis(rot.Yaw);
            pp.roll  = ue_wrap::NormalizeAxis(rot.Roll);
            // The copy's velocity and the row's age: a receiver's override of this stream starts from them.
            ue_wrap::FVector lin{};
            if (E::GetActorRootLinearVelocity(d.rootComp, actor, lin)) { pp.vel[0] = lin.X; pp.vel[1] = lin.Y; pp.vel[2] = lin.Z; }
            pp.sendTimeMs = static_cast<uint32_t>(now - d.openMs);
            s.PublishPropDrivePose(pp);   // queued: it goes out in its turn, refreshed until then
            if (turn == coop::net::PoseTurn::Join) next = k + 1;
            d.sentMs      = now;
        }
        if (moved) {   // a pose said again moves neither the rest clock nor the pose a creep is measured from
            d.everSent    = true;
            d.resend      = false;
            d.sentLoc     = loc;
            d.sentRot     = rot;
            d.lastMoveMs  = now;
            d.nextProbeMs = 0;
            if ((++sPublished % 120) == 1)
                UE_LOGI("[PROP-DRIVE] HOST publish eid=%u gen=%u %s -> (%.1f,%.1f,%.1f)",
                        d.eid, static_cast<unsigned>(d.gen), d.claimed ? "claimed" : "coasting",
                        loc.X, loc.Y, loc.Z);
            continue;
        }
        if (now - d.lastMoveMs >= kRestMs) {
            // A joined row outlives a still moment while its leader is in a hand: the constraint drags it again the moment
            // the hand moves. When the leader is let go its own row and join take over, and this row rests by the rule below.
            if (!d.claimed && d.cause == CoastCause::Joined && LeaderInAHand(d)) {
                d.nextProbeMs = now + kRestProbeMs;
                continue;
            }
            // A coast ends when the body has stood still AND is asleep, as a client author's does (prop_syncer_client
            // StepSyncing): a body that keeps creeping keeps streaming. A still body a player stands beside may stay awake
            // for as long as they stand there, and an open row keeps anyone from pushing it, so it ends there too
            // (EndsBesidePlayer; not a row toSleep keeps). An unread pose still ends at the last pose sent.
            bool beside = false;
            if (!d.claimed && poseRead && !BodyAsleepForEnd(actor)) {
                beside = !d.toSleep && EndsBesidePlayer(actor, loc);
                if (!beside) {
                    d.nextProbeMs = now + kRestProbeMs;
                    continue;
                }
            }
            if (!d.claimed) {
                const char* why = beside ? "still beside a player" : "rested";
                if (poseRead && !beside) SayTied(d, actor);
                if (poseRead)        SendEnd(s, d, actor, loc, rot, why);
                else if (d.everSent) SendEnd(s, d, actor, d.sentLoc, d.sentRot, why);
                if (beside) coop::props::body_push::MarkBeside(d.eid, actor);
                d.dead = true;
                continue;
            }
            d.nextProbeMs = now + kRestProbeMs;   // claimed and resting: the slow cadence
        }
    }
    g_turn = n ? (g_turn + next) % n : 0;
    g_driven.erase(std::remove_if(g_driven.begin(), g_driven.end(),
                                  [](const Driven& d) { return d.dead; }),
                   g_driven.end());
}

namespace {
// A part of the base computer that is awake: in no hand and without a row, it is followed until it rests.
void FollowWoken(void* part) {
    if (IsDriven(part) || InAHand(part)) return;
    static const char kWhy[] = "a part woke";
    if (!CoastCapReached(part, kWhy)) Coast(part, kWhy, CoastCause::Woken);
}

// The host's own ride and beam (coop/props/ride_claim): got off or let go, the row it claimed coasts.
constexpr coop::ride_claim::HostRow kHostRow{
    [](void* actor) { const Driven* d = Find(actor); return d && d->syncer == 0 && d->claimed; },
    [](void* actor) { Release(actor); }};
}  // namespace

void Pump(coop::net::Session& s, bool isHost) {
    coop::prop_syncer::Tick(s, isHost);   // first: the role for a feeder's Claim, and a client's rows of the props it syncs
    // A feeder, ahead of the push: the prop this player rides or holds.
    coop::ride_claim::Tick(&coop::prop_syncer::Claim, isHost ? &kHostRow : nullptr);
    coop::props::body_push::Tick(s, isHost);   // a feeder: the props a player's body walks into
    if (isHost) {
        // The order is the point: a client's rows are judged first, so the row's turn in Tick publishes what
        // this tick admitted, and the apply tick then advances the host's copies they just fed.
        coop::prop_syncer_host::Admit(s);
        coop::hung_props::Tick();
        coop::part_wake::Tick(s, &FollowWoken);   // ahead of the publish: a row it opens goes out this tick
        Tick(s);
    }
    coop::prop_drive_stream::TickApplyAndDrive(s);
    if (!isHost) coop::hung_props::TickClient();
}

void OnDisconnect() {
    coop::props::body_push::OnDisconnect();
    coop::hung_props::OnDisconnect();
    coop::prop_wire_parity::OnDisconnect();
    coop::ride_claim::OnDisconnect();
    g_driven.clear();
    g_turn = 0;
    g_coastRefused = 0;
    g_genByEid.clear();
    for (OpenedBy& o : g_openedBy) o = OpenedBy{};
    g_openedNext = 0;
    coop::prop_syncer_host::OnDisconnect();   // its buckets, hand-back records and counters go with the rows
    coop::prop_syncer::OnDisconnect();        // a client's table, backoffs and counters (a link that drops ends the session)
}

}  // namespace coop::prop_drive_host
