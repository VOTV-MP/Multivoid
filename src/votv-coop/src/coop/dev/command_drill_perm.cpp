// coop/dev/command_drill_perm.cpp -- see coop/dev/command_drill_perm.h.

#include "coop/dev/command_drill_perm.h"

#include "coop/commands/command_sync.h"
#include "coop/dev/command_drill.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/grants_sync.h"
#include "coop/session/local_grants.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

namespace coop::dev::command_drill_perm {
namespace {

namespace CS = coop::command_sync;
namespace DC = coop::dev::drill_chat;
namespace G = coop::permissions::grants;
namespace LG = coop::session::local_grants;

constexpr const char* kNode = "multivoid.kick";
constexpr const char* kReadyLine = "[CMD-DRILL] A ready";
constexpr const char* kGrantedLine = "[CMD-DRILL] H kick granted";
constexpr const char* kOnLine = "[CMD-DRILL] A kick on";
constexpr const char* kOffLine = "[CMD-DRILL] A kick off";
constexpr const char *kHostFailLine = "[CMD-DRILL] H failed", *kClientFailLine = "[CMD-DRILL] A failed";
constexpr const char *kDonePrefix = "Done: ", *kNoChangeReply = "No change.";   // /mv: a change made, none needed
constexpr const char* kNoticePrefix = "[mv] ";   // /mv's notice to a holder of the log node, not the reply
// A wait for the other peer or for a write: the bound after which the run says INVALID, never FAIL.
constexpr std::chrono::seconds kBound{90};

enum class Phase : uint8_t { WaitPeer, WaitGrantReply, WaitOn, WaitRevokeReply, WaitOff, Unwind, Done };

Arm g_arm = Arm::Perm;
bool g_began = false;
bool g_host = false;
int g_self = -1;
Phase g_phase = Phase::Done;
bool g_granted = false;     // the host holds a grant it has not taken back
bool g_judging = false;     // client: the host's cue `H kick granted` was seen
bool g_sawOn = false, g_sawOff = false;
std::chrono::steady_clock::time_point g_stepStart{};

const char* ArmName() { return g_arm == Arm::PermRed ? "permred" : "perm"; }

bool StartsWith(std::string_view s, const char* prefix) { return s.substr(0, std::strlen(prefix)) == prefix; }

bool KickBit(uint32_t bits) { return ((bits >> static_cast<uint32_t>(G::Projected::Kick)) & 1u) != 0; }

void EnterPhase(Phase p) {
    g_phase = p;
    g_stepStart = std::chrono::steady_clock::now();
}

bool Overdue() { return std::chrono::steady_clock::now() - g_stepStart >= kBound; }

void SetStale(bool on) {
    if (!g_host) return;
    coop::session::grants_sync::DevForceStaleSend(on);
}

// The line of `mv user #<n> permission set|unset multivoid.kick` for the client in slot 1.
void SendPermission(bool grant) {
    const std::string line = "mv user #" + std::to_string(coop::roster_ledger::Get(1).playerNo) +
                             (grant ? " permission set " : " permission unset ") + kNode + (grant ? " true" : "");
    UE_LOGI("[CMD-DRILL] %s: %s: /%s", ArmName(), grant ? "grant" : "revoke", line.c_str());
    CS::Submit(line);
}

void OnReply(std::string_view line);

void Cleanup() {
    SetStale(false);
    CS::RemoveReplyObserver(&OnReply);
    g_phase = Phase::Done;
}

// The verdict is known: the other end runs no later step, and a host that granted takes the grant back first.
void Stop() {
    DC::Say(g_host ? kHostFailLine : kClientFailLine);
    SetStale(false);
    // A grant still unanswered counts: it runs on the host whatever this run does next, and the revoke queues after it.
    if (g_host && (g_granted || g_phase == Phase::WaitGrantReply) && g_phase != Phase::Unwind) {
        SendPermission(false);
        EnterPhase(Phase::Unwind);
        return;
    }
    Cleanup();
}

void Fail(const char* what) {
    UE_LOGE("[CMD-DRILL] FAIL: %s: %s", ArmName(), what);
    Stop();
}

void Invalid(const char* what) {
    UE_LOGW("[CMD-DRILL] INVALID: %s: %s", ArmName(), what);
    coop::rig_verdict::Say((std::string("command_drill_") + ArmName()).c_str(), coop::rig_verdict::Outcome::Invalid,
                           "%s", what);
    Stop();
}

void Pass() {
    UE_LOGI("[CMD-DRILL] %s PASS", ArmName());
    Cleanup();
}

// The host's replies: /mv's answer to each of its two lines.
void OnReply(std::string_view line) {
    if (StartsWith(line, kNoticePrefix)) return;
    const bool done = StartsWith(line, kDonePrefix);
    const bool noChange = line == kNoChangeReply;
    if (g_phase == Phase::WaitGrantReply) {
        UE_LOGI("[CMD-DRILL] %s: grant %s: '%s'", ArmName(), done ? "confirmed" : "NOT confirmed",
                std::string(line.substr(0, 160)).c_str());
        // No change: the store already grants the node, so no write is coming to be seen.
        if (!done) return Invalid(noChange ? "the store already granted multivoid.kick" : "the grant was not confirmed");
        g_granted = true;
        DC::Say(kGrantedLine);
        return EnterPhase(Phase::WaitOn);
    }
    if (g_phase == Phase::WaitRevokeReply || g_phase == Phase::Unwind) {
        UE_LOGI("[CMD-DRILL] %s: revoke %s: '%s'", ArmName(), done || noChange ? "confirmed" : "NOT confirmed",
                std::string(line.substr(0, 160)).c_str());
        if (g_phase == Phase::Unwind) {
            g_granted = false;
            return Cleanup();
        }
        if (!done && !noChange) return Invalid("the revoke was not confirmed");
        g_granted = false;
        SetStale(false);
        return EnterPhase(Phase::WaitOff);
    }
}

// Every write of the projected bits this peer receives, with what was written (game thread). The client's eyes.
void OnBits(uint32_t, uint32_t bits) {
    if (!g_began || g_host || (g_phase != Phase::WaitOn && g_phase != Phase::WaitOff)) return;
    const bool kick = KickBit(bits);
    if (g_phase == Phase::WaitOn) {
        if (kick) g_sawOn = true;
        else if (g_judging) Fail("a write after the grant carries kick false");
    } else if (!kick) {
        g_sawOff = true;
    }
}

void HostStep(coop::net::Session* s) {
    if (DC::SeenHas(kClientFailLine) && g_phase != Phase::Unwind) {
        UE_LOGI("[CMD-DRILL] %s: the other end failed, no later step runs", ArmName());
        return Stop();
    }
    switch (g_phase) {
    case Phase::WaitPeer:
        // The bound counts from the client's world being ready: a client still joining is not a late one.
        if (!s->IsSlotWorldReady(1) || coop::roster_ledger::Get(1).playerNo == 0) {
            g_stepStart = std::chrono::steady_clock::now();
            return;
        }
        if (!DC::SeenHas(kReadyLine)) {
            if (Overdue()) Invalid("client A never said it was ready");
            return;
        }
        // The override resends what the host already sent, so the red waits for the first bits to have gone out.
        if (g_arm == Arm::PermRed) {
            if (!coop::session::grants_sync::BitsSentTo(1)) {
                if (Overdue()) Invalid("the host never sent client A its first bits");
                return;
            }
            SetStale(true);
        }
        SendPermission(true);
        return EnterPhase(Phase::WaitGrantReply);
    case Phase::WaitGrantReply:
    case Phase::WaitRevokeReply:
        if (Overdue()) Invalid("/mv never answered");
        return;
    case Phase::WaitOn:
        if (DC::SeenHas(kOnLine)) {
            SendPermission(false);
            return EnterPhase(Phase::WaitRevokeReply);
        }
        if (Overdue()) Invalid("client A never saw a write with the kick bit set");
        return;
    case Phase::WaitOff:
        if (DC::SeenHas(kOffLine)) return Pass();
        if (Overdue()) Invalid("client A never saw a write with the kick bit clear");
        return;
    case Phase::Unwind:
        if (Overdue()) {
            UE_LOGW("[CMD-DRILL] %s: the revoke was not answered; the grant may stand", ArmName());
            Cleanup();
        }
        return;
    case Phase::Done:
        return;
    }
}

void ClientStep() {
    if (DC::SeenHas(kHostFailLine)) {
        UE_LOGI("[CMD-DRILL] %s: the host failed, no later step runs", ArmName());
        return Cleanup();
    }
    switch (g_phase) {
    case Phase::WaitOn:
        if (!g_judging && DC::SeenHas(kGrantedLine)) g_judging = true;
        if (g_sawOn) {
            DC::Say(kOnLine);
            return EnterPhase(Phase::WaitOff);
        }
        if (Overdue()) Invalid("no write with the kick bit set came");
        return;
    case Phase::WaitOff:
        if (g_sawOff) {
            DC::Say(kOffLine);
            return Pass();
        }
        if (Overdue()) Invalid("no write with the kick bit clear came after the revoke");
        return;
    default:
        return;
    }
}

bool Begin(coop::net::Session* s, Arm arm) {
    g_host = s->role() == coop::net::Role::Host;
    if (!g_host && !coop::dev::command_drill::ClientReady(s)) return false;
    g_arm = arm;
    g_self = g_host ? 0 : static_cast<int>(coop::players::Registry::Get().LocalPeerId());
    g_granted = g_judging = g_sawOn = g_sawOff = false;
    g_began = true;
    if (g_host) {
        CS::AddReplyObserver(&OnReply);
        EnterPhase(Phase::WaitPeer);
    } else if (g_self != 1) {
        UE_LOGI("[CMD-DRILL] %s: slot %d stands by", ArmName(), g_self);
        g_phase = Phase::Done;
    } else if (!LG::AddBitsObserver(&OnBits)) {
        Invalid("the bits observer list is full");
    } else {
        EnterPhase(Phase::WaitOn);
        DC::Say(kReadyLine);
    }
    UE_LOGI("[CMD-DRILL] %s: slot %d begins", ArmName(), g_self);
    return true;
}

}  // namespace

void Tick(coop::net::Session* session, Arm arm) {
    if (!session || !session->running()) return;
    // The first Seen read starts the history that records the other peer's cue lines, so a peer reads it from
    // its first tick and not from the moment its script begins.
    if (!g_began) DC::SeenHas(kReadyLine);
    if (!g_began && !Begin(session, arm)) return;
    if (g_phase == Phase::Done) return;
    if (g_host) HostStep(session);
    else ClientStep();
}

void OnDisconnect() {
    if (g_granted) UE_LOGW("[CMD-DRILL] %s: the session ended with the grant still held", ArmName());
    Cleanup();
    g_began = false;
    g_granted = false;
}

}  // namespace coop::dev::command_drill_perm
