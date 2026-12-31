// coop/dev/ask_stuck_drill.cpp -- see coop/dev/ask_stuck_drill.h. The row, the words between the peers and the verdict.

#include "coop/dev/ask_stuck_drill.h"

#include "ask_stuck_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::ask_stuck_drill {

namespace {

coop::net::Session* g_session = nullptr;
bool g_installed = false, g_over = false;
bool g_hostPeer = false;   // this process's role, kept past the session's end
bool g_roleLatched = false, g_firstHost = false;   // its role at the first tick, kept for the process
uint32_t g_markBase = 0, g_read = 0;

constexpr char kTag[] = "ask-stuck";

const char* Text(detail::Miss m) {
    static const char* const kText[] = {
        "nothing",
        "the guest's world and body never stood ready",
        "a crowbar, the box or a lamp could not be put in front of the guest",
        "a spawned prop never took an element id",
        "the box could not be filled",
        "the box's contents never went out to the guest",
        "a guest's copy never stood ready to be taken",
        "the game's take or a lamp's use could not run",
        "a take ran on the guest's copy without asking",
        "an ask never closed",
        "an ask closed with no refusal, no expired wait and the copy still there",
        "the baseline take was not granted",
        "the baseline crowbar stayed on the host",
        "a peer did not answer",
        "the host's ask queue never emptied after the cause was let go",
        "the cause did not happen",
        "a lamp's use asked nothing of the host",
        "the host did not hold both lamp asks in its queue",
        "no beacon reached the guest while the gate was open",
        "the host serves no save slot to load again",
        "the second session's world did not load",
        "the second session could not be started",
        "the second hosted world never came up",
        "the second session's guest could not join",
        "the game took no row the drill made",
        "the held lane never had its rows waiting",
        "a take under the hold ended neither granted nor given up",
        "rows still waited after the hold was let go",
        "the game did not delete a row the drill made",
        "the refused row was not taken back here",
        "the waiting rows never came to the guest that joined again",
        "the signal lane's poll never ran",
        "the joiner's save was never seen cut with its lists",
        "no row was younger than the last poll at the flush",
        "the guest was ready before the lists were away",
        "the lists never came back and were seeded",
        "the game took no meadow row, or kept one",
    };
    static_assert(sizeof(kText) / sizeof(kText[0]) == static_cast<size_t>(detail::Miss::Count));
    const auto i = static_cast<size_t>(m);
    return i < static_cast<size_t>(detail::Miss::Count) ? kText[i] : "an unnamed condition";
}

}  // namespace

namespace detail {

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::ask_stuck_drill);
        for (Arm a : {Arm::Ready, Arm::Reservation, Arm::Body, Arm::Contents, Arm::Gate, Arm::Again, Arm::Swap,
                      Arm::Turns, Arm::Switches, Arm::PauseSignals, Arm::PauseMails, Arm::PauseHost, Arm::PauseRejoin,
                      Arm::Seed})
            if (v == ArmName(a)) return a;
        return Arm::Off;
    }();
    return arm;
}

const char* ArmName(Arm arm) {
    switch (arm) {
    case Arm::Ready:       return "ready";
    case Arm::Reservation: return "reservation";
    case Arm::Body:        return "body";
    case Arm::Contents:    return "contents";
    case Arm::Gate:        return "gate";
    case Arm::Again:       return "again";
    case Arm::Swap:        return "swap";
    case Arm::Turns:       return "turns";
    case Arm::Switches:    return "switches";
    case Arm::PauseSignals: return "pause_signals";
    case Arm::PauseMails:  return "pause_mails";
    case Arm::PauseHost:   return "pause_host";
    case Arm::PauseRejoin: return "pause_rejoin";
    case Arm::Seed:        return "seed";
    case Arm::Off:         break;
    }
    return "off";
}

bool FirstHost() { return g_firstHost; }

char Letter(End end) {
    switch (end) {
    case End::Granted:   return 'G';
    case End::QueueFull: return 'Q';
    case End::Refused:   return 'R';
    case End::Waited:    return 'N';
    case End::AtOnce:    return 'S';
    case End::NotReady:  return 'U';
    case End::Doubled:   return 'D';
    case End::KeyTaken:  return 'K';
    case End::None:      break;
    }
    return '-';
}

uint64_t Now() { return ::GetTickCount64(); }

void Fact(const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[ASK-STUCK] %s", buf);
}

void Send(Word word, uint32_t arg) {
    if (g_session)
        coop::dev::drill_marker::Send(*g_session, coop::dev::drill_marker::Tag::kAskStuck,
                                      (static_cast<uint32_t>(word) << 24) | (arg & 0x00FFFFFFu));
}

bool NextWord(Word& word, uint32_t& arg) {
    namespace DM = coop::dev::drill_marker;
    if (g_read >= DM::Count(DM::Tag::kAskStuck) - g_markBase) return false;
    const uint32_t token = DM::TokenAt(DM::Tag::kAskStuck, g_markBase + g_read);
    ++g_read;
    word = static_cast<Word>(token >> 24);
    arg = token & 0x00FFFFFFu;
    return true;
}

void Invalid(Miss what) {
    if (g_over) return;
    if (g_hostPeer) {
        InvalidHere(what);
        return;
    }
    g_over = true;
    Fact("not measured: %s", Text(what));
    Send(Word::Missed, static_cast<uint32_t>(what));
}

void InvalidHere(Miss what, const char* why) {
    if (g_over) return;
    g_over = true;
    const char* const sep = why ? ": " : "";
    if (!why) why = "";
    Fact("not measured: %s%s%s", Text(what), sep, why);
    HostLetGo(g_session);
    coop::rig_verdict::Say(kTag, coop::rig_verdict::Outcome::Invalid, "%s%s%s", Text(what), sep, why);
}

void Verdict(bool pass, const char* letters) {
    if (g_over) return;
    g_over = true;
    HostLetGo(g_session);   // a verdict said before the let-go leaves no cause held
    coop::rig_verdict::Say(kTag, pass ? coop::rig_verdict::Outcome::Pass : coop::rig_verdict::Outcome::Fail,
                           "%s: %s", ArmName(CurrentArm()), letters);
}

bool Over() { return g_over; }

}  // namespace detail

void Install() {
    if (detail::CurrentArm() == detail::Arm::Off || g_installed) return;
    g_installed = true;
    coop::dev::drill_marker::Enable();
    g_markBase = coop::dev::drill_marker::Count(coop::dev::drill_marker::Tag::kAskStuck);
    detail::AgainInstall();
}

void Tick(coop::net::Session* session) {
    if (detail::CurrentArm() == detail::Arm::Off || !session || !session->running()) return;
    g_session = session;
    Install();
    g_hostPeer = session->role() == coop::net::Role::Host;
    if (!g_roleLatched) {
        g_roleLatched = true;
        g_firstHost = g_hostPeer;
    }
    if (g_over) return;
    const bool many = detail::ManySessions(detail::CurrentArm());
    const bool pauses = detail::Pauses(detail::CurrentArm());
    const bool seeds = detail::CurrentArm() == detail::Arm::Seed;
    if (g_hostPeer) {
        if (seeds) detail::SeedHostTick(*session);
        else if (pauses) detail::PauseHostTick(*session);
        else if (many) detail::AgainHostTick(*session);
        else detail::HostTick(*session);
    } else if (session->connected()) {
        if (seeds) detail::SeedGuestTick(*session);
        else if (pauses) detail::PauseGuestTick(*session);
        else if (many) detail::AgainGuestTick(*session);
        else detail::GuestTick(*session);
    }
}

void OnNoSession(coop::net::Session& session) {
    const detail::Arm arm = detail::CurrentArm();
    const bool seeds = arm == detail::Arm::Seed;
    const bool rejoins = arm == detail::Arm::PauseRejoin || seeds;
    if ((!detail::ManySessions(arm) && !rejoins) || g_over) return;
    g_session = &session;
    if (seeds) detail::SeedNoSession();
    else if (rejoins) detail::PauseNoSession();
    else detail::AgainNoSession(session);
}

void OnDisconnect() {
    if (detail::CurrentArm() == detail::Arm::Off) return;
    g_markBase = coop::dev::drill_marker::Count(coop::dev::drill_marker::Tag::kAskStuck);
    g_read = 0;
    // An arm of many sessions keeps its steps and verdict past a session's end.
    if (detail::ManySessions(detail::CurrentArm())) {
        detail::AgainSessionEnded(g_session);
        return;
    }
    // A session that still runs: a host's last guest has left. The arm that waits for that keeps its steps and hold.
    if (g_session && g_session->running() && (detail::PauseGuestGone() || detail::SeedGuestGone())) return;
    // The guest of pause_rejoin and of seed keeps its steps over its own session's end, to join the same host again.
    if (detail::PauseGuestRejoins() || detail::SeedGuestRejoins()) return;
    detail::HostLetGo(g_session);
    detail::HostReset();
    detail::GuestReset();
    detail::PauseReset();
    detail::SeedReset();
    g_over = false;
}

}  // namespace coop::dev::ask_stuck_drill
