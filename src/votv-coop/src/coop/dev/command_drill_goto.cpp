// coop/dev/command_drill_goto.cpp -- see coop/dev/command_drill_goto.h.

#include "coop/dev/command_drill_goto.h"

#include "coop/commands/command_sync.h"
#include "command_drill_goto_judge.h"  // co-located private headers
#include "command_drill_goto_script.h"
#include "command_drill_goto_state.h"
#include "coop/dev/command_drill.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/routes.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace coop::dev::command_drill_goto {
namespace {

namespace CS = coop::command_sync;
namespace DC = coop::dev::drill_chat;
namespace D = coop::director;
namespace E = ue_wrap::engine;
namespace GJ = coop::dev::goto_judge;
namespace GS = coop::dev::goto_state;
using ue_wrap::FVector;
using namespace coop::dev::goto_script;   // the ops, their cue lines and the scripts

constexpr float kLongRingsCm[] = {10000.f, 8000.f, 6000.f};   // the long leg: the largest ring that yields a point
constexpr float kNearCm = GJ::kNearCm;
constexpr auto kStepBound = std::chrono::seconds(900);   // a step that waits on anything longer is INVALID
constexpr int kStandpoints = 8;
constexpr float kReachCm = 60.f;
constexpr const char *kRefusedPrefix = "The host has not given you this: ", *kMovedPrefix = "Teleported ";
constexpr const char *kDonePrefix = "Done: ", *kNoChangeReply = "No change.";   // /mv: a change made, none needed
constexpr const char* kSeatedReply = "You are seated: get out first.";

enum class Phase : uint8_t { Enter, Plan, Approach, Walk, Send, WaitReply, Judge, Hold };

Arm g_arm = Arm::Goto;
bool g_began = false;
int g_self = -1;                 // this peer's slot
const Op* g_ops = nullptr;
size_t g_n = 0, g_at = 0;
Phase g_phase = Phase::Enter;
std::string g_reply;             // the last reply line
std::shared_ptr<D::BackgroundWalk> g_walk;
FVector g_start{}, g_dest{};
std::chrono::steady_clock::time_point g_stepAt;   // when the current step began
int g_subject = -1;              // the slot whose position the judge reads
int g_rows = 0;
float g_legCm = 0.f;
bool g_granted = false;           // the host holds a grant it has not taken back
bool g_approached = false, g_placed = false;   // this leg walked near the other end; a state leg stands off it
int g_revoked = 0;               // confirmed revokes since the grants

bool Red() { return g_arm == Arm::GotoRed; }

const char* ArmName() {
    static const char* const kNames[] = {"goto", "gotored", "gotodeny", "gotostate"};
    return kNames[static_cast<int>(g_arm)];
}

bool StartsWith(std::string_view s, const char* prefix) { return s.substr(0, std::strlen(prefix)) == prefix; }

float Dist(const FVector& a, const FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// A slot's position as this peer sees it: its own body, or the puppet it holds for that slot.
bool PosOf(int slot, FVector& out) {
    auto& reg = coop::players::Registry::Get();
    if (slot == g_self) {
        void* me = reg.Local();
        return me && E::TryGetActorLocation(me, out);
    }
    if (slot < 0 || slot >= static_cast<int>(coop::players::kMaxPeers)) return false;
    coop::RemotePlayer* rp = reg.Puppet(static_cast<uint8_t>(slot));
    return rp && rp->valid() && rp->HasPose() && rp->TryGetLocation(out);   // before a pose it stands at its spawn
}

// The subject's pose-sample count, which tells the judge a puppet row from a re-read of the last one; an own body is
// read fresh each frame and needs none.
uint32_t StampOf(int slot) {
    return slot == g_self ? 0 : coop::puppet_drive::PosesTaken(slot);
}

void Advance() {
    ++g_at;
    g_phase = Phase::Enter;
    g_approached = g_placed = false;
    g_stepAt = std::chrono::steady_clock::now();
    GS::Reset();
}

void DropWalk() {
    if (g_walk && g_walk->state.load() == 0) D::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

void OnReply(std::string_view line);

void Cleanup() {
    DropWalk();
    CS::RemoveReplyObserver(&OnReply);
    g_at = g_n;
}

bool ClientScript() { return g_ops == kClientGoto || g_ops == kClientState; }

// The verdict is known: the other end runs no later leg, and a host that granted takes the grants back first.
void Stop() {
    if (g_ops == kHostGoto || g_ops == kHostState) DC::Say(kHostFailLine);
    if (ClientScript()) DC::Say(kClientFailLine);
    if (g_granted && g_self == 0 && g_ops != kHostRevoke) {
        DropWalk();
        g_ops = kHostRevoke;
        g_stepAt = std::chrono::steady_clock::now();
        g_n = std::size(kHostRevoke);
        g_at = 0;
        g_phase = Phase::Enter;
        return;
    }
    Cleanup();
}

void Fail(const char* what, const std::string& got = std::string()) {
    UE_LOGE("[CMD-DRILL] FAIL: %s: %s%s", ArmName(), what, got.c_str());
    Stop();
}

// A run that could not measure (a precondition missing, a walk that never finished): neither green nor red.
void Invalid(const char* what, const std::string& got = std::string()) {
    UE_LOGW("[CMD-DRILL] INVALID: %s: %s%s", ArmName(), what, got.c_str());
    coop::rig_verdict::Say((std::string("command_drill_") + ArmName()).c_str(), coop::rig_verdict::Outcome::Invalid,
                           "%s%s", what, got.c_str());
    Stop();
}

// "<verb> #<number>" names a player by the number the host minted, which every peer's roster holds.
std::string CommandFor(const char* verb, int slot) {
    return std::string(verb) + " #" + std::to_string(coop::roster_ledger::Get(slot).playerNo);
}

// Sends the command. A move's judge is armed first: where the moved player stands and its order count are read before
// the command goes, since the order can reach the subject ahead of the reply to the caller.
void Send(const char* verb, int slot) {
    const Op& op = g_ops[g_at];
    if (op.kind == Kind::Leg || op.kind == Kind::State) {
        const int subject = std::string_view(verb) == "tphere" ? slot : g_self;
        FVector from{};
        if (!PosOf(subject, from))
            return Invalid("could not read where the moved player stands, leg ", std::string(op.text));
        GJ::Arm(subject == g_self, subject == g_self && g_self == 0, from, StampOf(subject));
    }
    g_reply.clear();
    CS::Submit(CommandFor(verb, slot));
    g_phase = Phase::WaitReply;
}

// The host's own change to a player's permission: `mv user #<n> permission set <node> true`, or `unset <node>`.
void SendGrant(const Op& op, bool grant) {
    g_reply.clear();
    const std::string line = "mv user #" + std::to_string(coop::roster_ledger::Get(op.slot).playerNo) +
                             (grant ? " permission set " : " permission unset ") + op.text + (grant ? " true" : "");
    UE_LOGI("[CMD-DRILL] %s: %s: /%s", ArmName(), grant ? "grant" : "revoke", line.c_str());
    if (grant) { g_granted = true; g_revoked = 0; }
    CS::Submit(line);
    g_phase = Phase::WaitReply;
}

// A move was ordered: the judge reads `subject` against the destination, which is the expectation of the
// arm: the host's pose from before the command in the red arm, else where the other end stands now.
void OpenJudge(int subject, int destSlot) {
    g_subject = subject;
    if (!Red() && !PosOf(destSlot, g_dest))
        return Invalid("could not read where the destination stands, leg ", std::string(g_ops[g_at].text));
    GJ::Open(g_dest);
    g_phase = Phase::Judge;
}

void OnReply(std::string_view line) {
    if (g_phase != Phase::WaitReply) return;
    g_reply.assign(line.substr(0, 160));
    const Op& op = g_ops[g_at];
    const bool moved = StartsWith(line, kMovedPrefix);
    if (op.kind == Kind::Grant || op.kind == Kind::Revoke) {
        const bool grant = op.kind == Kind::Grant;
        const bool done = StartsWith(line, kDonePrefix) || line == kNoChangeReply;
        UE_LOGI("[CMD-DRILL] %s: %s %s %s: '%s'", ArmName(), grant ? "grant" : "revoke", op.text,
                done ? "confirmed" : "NOT confirmed", ue_wrap::log::Text(g_reply).c_str());
        if (!done) {   // a grant or a revoke the store did not take leaves it unknown: no verdict is read on it
            UE_LOGE("[CMD-DRILL] %s: %s of %s was not confirmed", ArmName(), grant ? "the grant" : "the revoke",
                    op.text);
            return Invalid(grant ? "the grant was not confirmed, node " : "the revoke was not confirmed, node ",
                           std::string(op.text) + ", reply " + g_reply);
        }
        if (!grant && ++g_revoked >= 2) g_granted = false;
        return Advance();
    }
    if (op.kind == Kind::Deny) {
        if (moved) return Fail("a refused command moved a player: ", g_reply);
        if (!StartsWith(line, kRefusedPrefix)) return Fail("the reply was not the permission refusal: ", g_reply);
        PosOf(g_self, g_start);
        return Advance();
    }
    if (op.kind == Kind::State) {
        if (op.state != GS::Subject::Seated)
            return moved ? OpenJudge(g_self, 0) : Fail("the command was refused: ", g_reply);
        // A seated subject is refused and stays: a move would leave the player flagged seated and the ATV behind.
        if (moved) return Fail("a seated player was teleported: ", g_reply);
        if (g_reply != kSeatedReply) return Fail("the reply was not the seated refusal: ", g_reply);
        g_rows = 0;
        g_phase = Phase::Hold;   // g_start was read at the send
        return;
    }
    if (!moved) return Fail("the command was refused: ", g_reply);
    const bool bring = std::string_view(op.verb) == "tphere";
    OpenJudge(bring ? op.slot : g_self, bring ? g_self : op.slot);
}

// A route is asked from where the walker stands, so a far end is first walked to by the director (which stages a
// long walk itself, as every drill's walk): within 1.5 rings of it, the ring about the other end's own centre
// and height is asked from there and walked to.
void LegPlan(const Op& op) {
    FVector about{}, mine{};
    void* me = coop::players::Registry::Get().Local();
    if (!me || !PosOf(op.slot, about) || !E::TryGetActorLocation(me, mine)) return;
    const float needCm = op.ringCm > 0.f ? op.ringCm : kLongRingsCm[0];
    if (!g_approached && Dist(mine, about) > 1.5f * needCm) {
        g_approached = true;
        UE_LOGI("[CMD-DRILL] %s leg '%s': %.0f cm from slot %d, walking to within %.0f cm of it", ArmName(), op.text,
                Dist(mine, about), op.slot, needCm);
        g_walk = D::StartBackgroundWalk(about, needCm, GS::kWalkDeadlineS);
        g_phase = Phase::Approach;
        return;
    }
    std::vector<FVector> ring;
    std::string trace;
    float ringCm = op.ringCm;
    if (ringCm > 0.f) {
        ring = D::ReachableStandpoints(me, about, ringCm, kStandpoints, kReachCm, &about.Z, &trace);
    } else {
        for (const float r : kLongRingsCm) {
            ring = D::ReachableStandpoints(me, about, r, kStandpoints, kReachCm, &about.Z, &trace);
            ringCm = r;
            if (!ring.empty()) break;
        }
    }
    if (ring.empty())
        return Invalid("no route reaches a standpoint about the other end, leg ",
                       std::string(op.text) + ": " + trace.substr(trace.size() > 240 ? trace.size() - 240 : 0));
    UE_LOGI("[CMD-DRILL] %s leg '%s': walking to a standpoint %.0f cm from slot %d", ArmName(), op.text, ringCm,
            op.slot);
    g_legCm = ringCm;
    g_walk = D::StartBackgroundWalk(ring[0], kReachCm, GS::kWalkDeadlineS);
    g_phase = Phase::Walk;
}

// State 2 is the director's own word: a walk that failed names its reason (FAIL, an event). A walk that the
// deadline ended, the session ended or that never started measured nothing: INVALID, never a FAIL.
void LegWalk(const Op& op) {
    const int state = g_walk ? g_walk->state.load() : 2;
    if (state == 0) return;
    if (state == 2) {
        std::string why;
        const bool unfinished = GS::Unfinished(g_walk.get(), why);
        if (unfinished) return Invalid("the walk did not finish, leg ", std::string(op.text) + ", " + why);
        return Fail("the walk failed, leg ", std::string(op.text) + ", " + why);
    }
    if (g_phase == Phase::Approach) {
        g_phase = Phase::Plan;
        return;
    }
    if (op.kind == Kind::State) {   // stood off the host: the state is put on, then /tp
        g_placed = true;
        g_phase = Phase::Enter;
        return;
    }
    if (Red()) PosOf(0, g_dest);  // the red arm's expectation, read before the move it should not see
    g_phase = Phase::Send;
}

// The state leg's move has landed and settled: what the player reads as is logged (the move is judged by position).
void StateDone(const Op& op, void* me) {
    bool seated = false, ragdoll = false, dead = false;
    GS::Read(me, g_self, seated, ragdoll, dead);
    UE_LOGI("[CMD-DRILL] gotostate %s: reply '%s' start %.0f cm from the destination, final %.0f; "
            "seat kept %d ragdoll %d dead %d",
            op.text, ue_wrap::log::Text(g_reply).c_str(), Dist(g_start, g_dest), GJ::DestCm(), seated ? 1 : 0, ragdoll ? 1 : 0,
            dead ? 1 : 0);
    GS::Leave(op.state, me);
    Advance();
}

// One row of the subject against the destination, once its move has landed (command_drill_goto_judge.h): PASS after
// kRows fresh rows near it, FAIL after kRows fresh rows still farther off (a revert, or a landing elsewhere), INVALID
// when the move never lands or never settles. A state leg then logs what the player reads as.
void Judge(const Op& op) {
    FVector s{};
    if (!PosOf(g_subject, s)) return;
    char got[112];
    std::snprintf(got, sizeof(got), ", slot %d stands %.0f cm from the destination after a %.0f cm leg", g_subject,
                  GJ::DestCm(), g_legCm);
    switch (GJ::Tick(s, StampOf(g_subject))) {
    case GJ::Verdict::Open: return;
    case GJ::Verdict::Bound:
        return Invalid(GJ::Landed() ? "the move never settled, leg " : "the move never landed, leg ",
                       std::string(op.text) + got);
    case GJ::Verdict::Failed: return Fail("the move did not hold, leg ", std::string(op.text) + got);
    case GJ::Verdict::Passed: break;
    }
    UE_LOGI("[CMD-DRILL] %s leg '%s' moved slot %d to within %.0f cm of the destination (a %.0f cm leg)", ArmName(),
            op.text, g_subject, GJ::DestCm(), g_legCm);
    if (op.kind == Kind::State) return StateDone(op, coop::players::Registry::Get().Local());
    Advance();
}

void Hold() {
    FVector s{};
    if (!PosOf(g_self, s)) return;
    if (Dist(s, g_start) > kNearCm) return Fail("a refused command moved the caller");
    if (++g_rows >= GJ::kRows) Advance();
}

// Stands the caller off the host (a state leg that measures a move starts away from where it ends), puts it in the
// state, then /tp. A state that cannot be reached is no measurement: INVALID, never a quiet PASS.
void StateEnter(const Op& op, void* me) {
    if (op.ringCm > 0.f && !g_placed) {
        g_phase = Phase::Plan;
        return;
    }
    std::string why;
    switch (GS::Enter(op.state, me, g_self, why)) {
    case GS::Entry::Pending: return;
    case GS::Entry::In: g_phase = Phase::Send; return;
    case GS::Entry::Unmeasured: return Invalid("a state leg was not measured, leg ", std::string(op.text) + ", " + why);
    case GS::Entry::Failed: return Fail("a state leg could not be reached, leg ", std::string(op.text) + ", " + why);
    }
}

void Finish() {
    UE_LOGI("[CMD-DRILL] %s PASS", ArmName());
    Cleanup();
}

bool Begin(coop::net::Session* s, Arm arm) {
    const bool host = s->role() == coop::net::Role::Host;
    if (!host && !coop::dev::command_drill::ClientReady(s)) return false;
    g_arm = arm;
    g_self = host ? 0 : static_cast<int>(coop::players::Registry::Get().LocalPeerId());
    const bool goto_ = arm == Arm::Goto || arm == Arm::GotoRed;
    if (host) {
        g_ops = goto_ ? kHostGoto : arm == Arm::GotoState ? kHostState : kHostOnly;
        g_n = goto_ ? std::size(kHostGoto) : arm == Arm::GotoState ? std::size(kHostState) : std::size(kHostOnly);
    } else if (g_self == 1) {
        g_ops = goto_ ? kClientGoto : arm == Arm::GotoDeny ? kClientDeny : kClientState;
        g_n = goto_ ? std::size(kClientGoto) : arm == Arm::GotoDeny ? std::size(kClientDeny) : std::size(kClientState);
    } else {
        g_ops = kIdle;
        g_n = std::size(kIdle);
    }
    g_at = 0;
    g_phase = Phase::Enter;
    g_began = true;
    g_stepAt = std::chrono::steady_clock::now();
    CS::AddReplyObserver(&OnReply);
    UE_LOGI("[CMD-DRILL] %s: slot %d runs %zu steps", ArmName(), g_self, g_n);
    return true;
}

void Step(coop::net::Session* s) {
    if (std::chrono::steady_clock::now() - g_stepAt > kStepBound)   // a wait no event ended: no verdict, never a hang
        return Invalid("a step waited on nothing that came, step ",
                       std::to_string(g_at) + ", phase " + std::to_string(static_cast<int>(g_phase)));
    const Op& op = g_ops[g_at];
    void* me = coop::players::Registry::Get().Local();
    const char* otherFailed = (g_ops == kHostGoto || g_ops == kHostState) ? kClientFailLine
                              : ClientScript() ? kHostFailLine : nullptr;
    if (otherFailed && DC::SeenHas(otherFailed)) {
        UE_LOGI("[CMD-DRILL] %s: the other end failed, no later leg runs", ArmName());
        return Stop();
    }
    switch (op.kind) {
    case Kind::WaitPeers: {
        // The goto arms need both clients, the others only the first; a client has a body here after its first pose.
        FVector at{};
        for (int c = 1; c <= (g_arm == Arm::Goto || g_arm == Arm::GotoRed ? 2 : 1); ++c)
            if (!s->IsSlotWorldReady(c) || !PosOf(c, at)) return;
        return Advance();
    }
    case Kind::WaitGo:
        if (DC::SeenHas(kGoLine)) Advance();
        return;
    case Kind::Say:
        DC::Say(op.text);
        return Advance();
    case Kind::WaitCue:
        if (DC::SeenHas(op.text)) Advance();
        return;
    case Kind::Grant:
    case Kind::Revoke:
        if (g_phase == Phase::Enter) SendGrant(op, op.kind == Kind::Grant);
        return;
    case Kind::Leg:
        switch (g_phase) {
        case Phase::Enter: g_phase = Phase::Plan; return;
        case Phase::Plan: return LegPlan(op);
        case Phase::Approach:
        case Phase::Walk: return LegWalk(op);
        case Phase::Send: return Send(op.verb, op.slot);
        case Phase::Judge: return Judge(op);
        default: return;
        }
    case Kind::Deny:
        if (g_phase == Phase::Enter) Send(op.verb, 0);
        return;
    case Kind::Hold:
        if (g_phase == Phase::Enter) {
            g_rows = 0;
            g_phase = Phase::Hold;
        }
        return Hold();
    case Kind::State:
        if (!me) return;
        switch (g_phase) {
        case Phase::Enter: return StateEnter(op, me);
        case Phase::Plan: return LegPlan(op);
        case Phase::Approach:
        case Phase::Walk: return LegWalk(op);
        case Phase::Send:
            if (!PosOf(g_self, g_start) || !PosOf(0, g_dest)) return;
            return Send("tp", 0);
        case Phase::Judge: return Judge(op);
        case Phase::Hold: return Hold();
        default: return;
        }
    case Kind::Finish: return Finish();
    case Kind::End:
        if (g_self > 1) UE_LOGI("[CMD-DRILL] %s: slot %d stands by", ArmName(), g_self);
        return Cleanup();
    }
}

}  // namespace

void Tick(coop::net::Session* session, Arm arm) {
    if (!session || !session->running()) return;
    // The first Seen read starts the history that records the host's cue lines, so a client reads it
    // from its first tick and not from the moment its script begins.
    if (!g_began) DC::SeenHas(kGoLine);
    if (!g_began && !Begin(session, arm)) return;
    if (g_at >= g_n) return;
    Step(session);
}

void OnDisconnect() {
    if (g_granted) UE_LOGW("[CMD-DRILL] %s: the session ended with the grants still held", ArmName());
    Cleanup();
    g_began = false;
    g_granted = false;
    g_revoked = 0;
    GS::Reset();
}

}  // namespace coop::dev::command_drill_goto
