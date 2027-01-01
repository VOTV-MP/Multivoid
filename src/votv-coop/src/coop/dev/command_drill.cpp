// coop/dev/command_drill.cpp -- see coop/dev/command_drill.h.

#include "coop/dev/command_drill.h"

#include "coop/commands/command_registry.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/command_drill_goto.h"
#include "coop/dev/command_drill_perm.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace coop::dev::command_drill {
namespace {

namespace CS = coop::command_sync;

enum class Mode : uint8_t { Off, On, Red, Grant, GrantRed, HostDeny, Spot, Goto, GotoRed, GotoDeny, GotoState, Perm, PermRed };

Mode ModeNow() {
    static const Mode mode = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::command_drill);
        return v == "on"          ? Mode::On
               : v == "red"       ? Mode::Red
               : v == "grant"     ? Mode::Grant
               : v == "grantred"  ? Mode::GrantRed
               : v == "hostdeny"  ? Mode::HostDeny
               : v == "spot"      ? Mode::Spot
               : v == "goto"      ? Mode::Goto
               : v == "gotored"   ? Mode::GotoRed
               : v == "gotodeny"  ? Mode::GotoDeny
               : v == "gotostate" ? Mode::GotoState
               : v == "perm"      ? Mode::Perm
               : v == "permred"   ? Mode::PermRed
                                  : Mode::Off;
    }();
    return mode;
}

bool IsGrantMode() { return ModeNow() == Mode::Grant || ModeNow() == Mode::GrantRed; }

// The goto arms run their own script (command_drill_goto.cpp); false for every other mode.
bool GotoArmOf(command_drill_goto::Arm& arm) {
    switch (ModeNow()) {
    case Mode::Goto: arm = command_drill_goto::Arm::Goto; return true;
    case Mode::GotoRed: arm = command_drill_goto::Arm::GotoRed; return true;
    case Mode::GotoDeny: arm = command_drill_goto::Arm::GotoDeny; return true;
    case Mode::GotoState: arm = command_drill_goto::Arm::GotoState; return true;
    default: return false;
    }
}

// The perm arms run their own script (command_drill_perm.cpp); false for every other mode.
bool PermArmOf(command_drill_perm::Arm& arm) {
    switch (ModeNow()) {
    case Mode::Perm: arm = command_drill_perm::Arm::Perm; return true;
    case Mode::PermRed: arm = command_drill_perm::Arm::PermRed; return true;
    default: return false;
    }
}

enum class Phase : uint8_t {
    Ready, WaitA, SendLong, WaitLong, SendControl, WaitControl, SendB, WaitB, WaitFirst, Done
};

Phase g_phase = Phase::Ready;
bool g_isHost = false;
int g_replies = 0;   // phase A lines seen
int g_accepted = 0;  // phase B unknown-command lines seen before the rate notice

constexpr const char* kHelpHeader = "Commands you can use:";
constexpr const char* kHelpHeaderRed = "Commands you may use:";
constexpr const char* kHelpLine =
    "/help [command...] -- Lists the commands you can use, or shows how to use one.";
constexpr const char* kUnknownLine = "Unknown command '/nosuchcommand'. Type /help for the commands.";
constexpr const char* kRateNotice = "Too many commands -- wait a moment.";
constexpr int kBurstLines = 6;

// The longest line a request carries (protocol.h). A line one
// byte past it is refused where it is typed, on either role, and spends no command token; a line
// of exactly this length is dispatched.
constexpr size_t kLineMax = sizeof(coop::net::CommandRequestPayload::text);
constexpr const char* kTooLongLine = "That line is too long.";

// Phase A's lines after the header: what `/help` and an unknown command answer. `/help` lists every command in the order of
// the commands' own table, which the list is read from, so a new command needs no line here. The host is the console and may
// use them all; a client, whom the host gave nothing, has those a node grants by default.
std::vector<std::string> g_linesA;

bool DefaultGranted(const coop::commands::Registry& reg, const std::string& node) {
    const coop::commands::NodeDecl* const d = node.empty() ? nullptr : reg.FindNode(node);
    return d && d->defaultGranted;
}

std::vector<std::string> LinesA(bool host) {
    std::vector<std::string> lines;
    const coop::commands::Registry& reg = CS::Commands();
    for (const coop::commands::CommandSpec* c : reg.AllVerbs())
        if (host || DefaultGranted(reg, reg.NodeOf(*c)) || DefaultGranted(reg, c->alsoNode))
            lines.push_back(reg.Usage(*c) + " -- " + c->description);
    lines.push_back(kUnknownLine);
    return lines;
}

// grant / grantred / hostdeny send one line and read its first reply.
constexpr const char* kUnbanLine = "unban 00000000";
constexpr const char* kBanidLine = "banid 00000000000000000000000000000000";
constexpr const char* kNoBanReply = "No ban matches 00000000.";
constexpr const char* kRefusedPrefix = "The host has not given you this: ";
constexpr const char* kUnbanRefusedPrefix = "The host has not given you this: /unban";

bool StartsWith(std::string_view s, std::string_view prefix) {
    return s.substr(0, prefix.size()) == prefix;
}

void Observe(std::string_view line);

void Finish() {
    g_phase = Phase::Done;
    CS::RemoveReplyObserver(&Observe);
}

void Fail(int n, std::string_view got, const char* want) {
    UE_LOGE("[CMD-DRILL] FAIL: reply %d was '%s', expected '%s'", n, std::string(got).c_str(), want);
    Finish();
}

void OnPhaseA(std::string_view line) {
    const int count = 1 + static_cast<int>(g_linesA.size());
    const int i = g_replies;
    const char* want = i == 0 ? (ModeNow() == Mode::Red ? kHelpHeaderRed : kHelpHeader) : g_linesA[i - 1].c_str();
    if (line != want) { Fail(i + 1, line, want); return; }
    if (++g_replies < count) return;
    g_phase = Phase::SendLong;
}

// The reply to the 204-byte line: the local refusal, the same text on both roles.
void OnTooLong(std::string_view line) {
    if (line != kTooLongLine) { Fail(g_replies + 1, line, kTooLongLine); return; }
    ++g_replies;
    g_phase = g_isHost ? Phase::SendControl : Phase::SendB;
}

// The host's reply to its own 203-byte line: not cut, so it carries the whole 203-byte word.
std::string HostControlReply() {
    return "Unknown command '/" + std::string(kLineMax, 'x') + "'. Type /help for the commands.";
}

void OnControl(std::string_view line) {
    const std::string want = HostControlReply();
    if (line != want) { Fail(g_replies + 1, line, want.c_str()); return; }
    ++g_replies;
    UE_LOGI("[CMD-DRILL] host DONE");
    Finish();
}

void OnPhaseB(std::string_view line) {
    if (line == kUnknownLine) {
        // All kBurstLines answered and none limited: the notice will never come, so end here.
        if (++g_accepted < kBurstLines) return;
    } else if (line != kRateNotice) {
        Fail(3 + g_accepted + 1, line, kRateNotice);
        return;
    }
    if (g_accepted < 1 || g_accepted > kBurstLines - 1) {
        UE_LOGE("[CMD-DRILL] FAIL: %d of %d lines were answered before the rate notice, expected 1 to %d",
                g_accepted, kBurstLines, kBurstLines - 1);
        Finish();
        return;
    }
    UE_LOGI("[CMD-DRILL] client DONE (accepted %d of %d, told once)", g_accepted, kBurstLines);
    Finish();
}

// The client's one line of grant / grantred: the first reply says whether the host's permissions
// let it through (`unban` with nothing banned answers kNoBanReply).
void OnGrantReply(std::string_view line) {
    if (line == kNoBanReply) UE_LOGI("[CMD-DRILL] grant PASS");
    else if (StartsWith(line, kRefusedPrefix)) UE_LOGE("[CMD-DRILL] FAIL: refused");
    else UE_LOGE("[CMD-DRILL] FAIL: reply '%s'", std::string(line).c_str());
    Finish();
}

// The host's one line of hostdeny: its own permission file denies it /unban.
void OnHostDenyReply(std::string_view line) {
    if (StartsWith(line, kUnbanRefusedPrefix)) UE_LOGI("[CMD-DRILL] hostdeny PASS");
    else UE_LOGE("[CMD-DRILL] FAIL: hostdeny reply '%s'", std::string(line).c_str());
    Finish();
}

// The host's one line of spot: the place it stands at, saved. What the place is good for is in the reply.
void OnSpotReply(std::string_view line) {
    const bool saved = StartsWith(line, "Saved \"rig test\"");
    coop::rig_verdict::Say("command-spot", saved ? coop::rig_verdict::Outcome::Pass : coop::rig_verdict::Outcome::Fail,
                           "the reply was: %s", std::string(line).c_str());
    Finish();
}

// Every delivered reply line of this peer, in order.
void Observe(std::string_view line) {
    if (g_phase == Phase::WaitA) OnPhaseA(line);
    else if (g_phase == Phase::WaitLong) OnTooLong(line);
    else if (g_phase == Phase::WaitControl) OnControl(line);
    else if (g_phase == Phase::WaitB) OnPhaseB(line);
    else if (g_phase == Phase::WaitFirst && ModeNow() == Mode::HostDeny) OnHostDenyReply(line);
    else if (g_phase == Phase::WaitFirst && ModeNow() == Mode::Spot) OnSpotReply(line);
    else if (g_phase == Phase::WaitFirst) OnGrantReply(line);
}

}  // namespace

bool ClientReady(coop::net::Session* s) {
    return s->connected() && coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void Tick(coop::net::Session* session) {
    if (ModeNow() == Mode::Off || !session || !session->running()) return;
    command_drill_goto::Arm gotoArm = command_drill_goto::Arm::Goto;
    if (GotoArmOf(gotoArm)) return command_drill_goto::Tick(session, gotoArm);
    command_drill_perm::Arm permArm = command_drill_perm::Arm::Perm;
    if (PermArmOf(permArm)) return command_drill_perm::Tick(session, permArm);
    switch (g_phase) {
    case Phase::Ready:
        g_isHost = session->role() == coop::net::Role::Host;
        // grant and grantred are a client's, hostdeny and spot the host's: the other role has nothing to do.
        if (((ModeNow() == Mode::HostDeny || ModeNow() == Mode::Spot) && !g_isHost) || (IsGrantMode() && g_isHost)) {
            g_phase = Phase::Done;
            return;
        }
        if (!g_isHost && !ClientReady(session)) return;
        if (ModeNow() == Mode::Spot && !coop::players::Registry::Get().Local()) return;  // no body to save the place of yet
        g_replies = 0;
        g_accepted = 0;
        CS::AddReplyObserver(&Observe);
        if (ModeNow() == Mode::HostDeny || IsGrantMode()) {
            g_phase = Phase::WaitFirst;
            CS::Submit(ModeNow() == Mode::GrantRed ? kBanidLine : kUnbanLine);
            UE_LOGI("[CMD-DRILL] %s sent its line", g_isHost ? "host" : "client");
            return;
        }
        if (ModeNow() == Mode::Spot) {
            g_phase = Phase::WaitFirst;
            CS::Submit("save rig test");
            return;
        }
        g_linesA = LinesA(g_isHost);
        // One line known by heart, so that an empty or broken table does not agree with an empty answer.
        if (std::find(g_linesA.begin(), g_linesA.end(), kHelpLine) == g_linesA.end()) {
            Fail(0, "no /help in the commands' table", kHelpLine);
            return;
        }
        g_phase = Phase::WaitA;
        CS::Submit("help");
        CS::Submit("nosuchcommand");
        UE_LOGI("[CMD-DRILL] %s sent phase A, %zu lines to come", g_isHost ? "host" : "client", g_linesA.size() + 1);
        return;
    case Phase::SendLong:
        g_phase = Phase::WaitLong;
        CS::Submit(std::string(kLineMax + 1, 'x'));
        UE_LOGI("[CMD-DRILL] %s sent a %zu-byte line", g_isHost ? "host" : "client", kLineMax + 1);
        return;
    case Phase::SendControl:
        g_phase = Phase::WaitControl;
        CS::Submit(std::string(kLineMax, 'x'));
        UE_LOGI("[CMD-DRILL] host sent a %zu-byte line", kLineMax);
        return;
    case Phase::SendB:
        g_phase = Phase::WaitB;
        for (int i = 0; i < kBurstLines; ++i) CS::Submit("nosuchcommand");
        UE_LOGI("[CMD-DRILL] client sent phase B (%d lines)", kBurstLines);
        return;
    case Phase::WaitA:
    case Phase::WaitLong:
    case Phase::WaitControl:
    case Phase::WaitB:
    case Phase::WaitFirst:
    case Phase::Done:
        return;
    }
}

void OnDisconnect() {
    command_drill_goto::OnDisconnect();
    command_drill_perm::OnDisconnect();
    CS::RemoveReplyObserver(&Observe);
    g_phase = Phase::Ready;
    g_replies = 0;
    g_accepted = 0;
}

}  // namespace coop::dev::command_drill
