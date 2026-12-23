// coop/dev/laptop_power_drill_arms.cpp -- the arms of coop/dev/laptop_power_drill other than the walk, on the host:
// join-on and join-mid (two lives of the client, mp.py smoke --rejoin) and alone (a host with no client ever). Each
// stage waits for an event: a word of the client, a change of the peer in slot 1, the computer's rest.

#include "laptop_power_drill_host.h"

#include "coop/interactables/laptop_power_intent.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/core/log.h"

namespace coop::dev::laptop_power_drill::detail::host {
namespace {

namespace LP = coop::laptop_power;
namespace PI = coop::laptop_power_intent;
namespace RV = coop::rig_verdict;

enum class Stage : uint8_t {
    Start,     // the first client's ready word
    Settle,    // the computer comes to rest
    Gone,      // the first life leaves
    Rejoin,    // the second life connects
    Mid,       // join-mid: chains until the joiner's world is ready
    Ready,     // the joiner's ready word
    Settle2,
    Report2,
    Off,       // alone: at rest off, then two presses
    OnDone,
    OffDone,
    Done
};

Stage    g_stage = Stage::Start;
uint32_t g_firstLife = 0;     // the first life's peer generation
bool     g_first = false;     // alone: what the first press left
uint32_t g_sentBase = 0;      // alone: the levels the lane had sent

void To(Stage s) {
    g_stage = s;
    EndWait();
}

bool ReadyOrBound(coop::net::Session& s, const char* what) {
    if (State().clientReady) return true;
    if (s.IsSlotWorldReady(1)) Bound(what);
    return false;
}

bool ComputerThere(const LP::View& v) {
    if (v.computer && v.watching) return true;
    Finish(RV::Outcome::Invalid, "the host's computer or the watch on its graph is not there");
    return false;
}

// The host's press from rest. False, the run INVALID, when it did not run or started no chain.
bool PressStartsChain(const LP::View& v, const char* arm) {
    if (!Press(kPowerAction)) return false;
    if (LP::Read().counts.armed != v.counts.armed) return true;
    Finish(RV::Outcome::Invalid, "%s: the host's press started no chain", arm);
    return false;
}

// The end of the first life: told to leave, then gone from slot 1. The rejoin marker is what the rig waits for.
void SendAway(coop::net::Session& s) {
    g_firstLife = s.peerGenerationForSlot(1);
    State().leaveAsked = true;
    SendWord(s, Word::Leave, 0);
    To(Stage::Gone);
}

bool Gone(coop::net::Session& s, const char* arm) {
    if (s.HasPeerConn(1) && s.peerGenerationForSlot(1) == g_firstLife) {
        Bound("the first life's leave");
        return false;
    }
    UE_LOGI("pc-power-drill: REJOIN MARKER %s -- the first life is gone", arm);
    State().clientReady = false;
    To(Stage::Rejoin);
    return true;
}

}  // namespace

void JoinOnTick(coop::net::Session& s) {
    const LP::View v = LP::Read();
    switch (g_stage) {
    case Stage::Start:
        if (!ReadyOrBound(s, "the client's ready word") || !ComputerThere(v)) return;
        NewStep();
        if (!v.power.isOpened && !Press(kPowerAction)) return;
        To(Stage::Settle);
        return;
    case Stage::Settle:
        if (!Settled(v)) {
            Bound("join-on: the host's computer at rest");
            return;
        }
        // The first life is not judged: the walk arm judges a client in the session, this arm the joiner.
        if (!v.power.isOpened) {
            Finish(RV::Outcome::Fail, "join-on first life: host isOpened=0, expected 1");
            return;
        }
        UE_LOGI("pc-power-drill: PASS join-on first life: host isOpened=1");
        SendAway(s);
        return;
    case Stage::Settle2:
        if (!Settled(v)) {
            Bound("join-on: the host's computer at rest");
            return;
        }
        Ask(s, v);
        To(Stage::Report2);
        return;
    case Stage::Gone:
        Gone(s, "join-on");
        return;
    case Stage::Rejoin:
        // The boot before the joiner's world is the rig's to watch.
        if (!s.HasPeerConn(1) || s.peerGenerationForSlot(1) == g_firstLife) return;
        To(Stage::Ready);
        return;
    case Stage::Ready:
        if (!ReadyOrBound(s, "join-on: the joiner's ready word")) return;
        State().leaveAsked = false;
        NewStep();
        To(Stage::Settle2);
        return;
    case Stage::Report2: {
        const Answer& a = State().answer;
        if (!a.in) {
            Bound("join-on: the joiner's answer");
            return;
        }
        const bool host = v.power.isOpened;
        const uint32_t armed = ArmedSince();
        if (!host || !a.opened || armed != 0) {
            Finish(RV::Outcome::Fail, "join-on: host isOpened=%d, the joiner %d, expected 1; armed +%u (expected 0); "
                   "the joiner's presses %u, shortened %u", host, a.opened, armed, a.presses, a.shortened);
            return;
        }
        if (a.presses == 0) {
            Finish(RV::Outcome::Invalid, "join-on: the joiner's computer is on with no press of the lane: it did not "
                   "load off, so the fast route was not tried");
            return;
        }
        if (a.shortened == 0) {
            Finish(RV::Outcome::Fail, "join-on: the joiner followed with %u press(es), none by the shortened chain",
                   a.presses);
            return;
        }
        To(Stage::Done);
        Finish(RV::Outcome::Pass, "join-on: host isOpened=1, the joiner 1; armed +0; its presses %u, shortened %u",
               a.presses, a.shortened);
        return;
    }
    default: return;
    }
}

void JoinMidTick(coop::net::Session& s) {
    const LP::View v = LP::Read();
    switch (g_stage) {
    case Stage::Start:
        if (!ReadyOrBound(s, "the client's ready word") || !ComputerThere(v)) return;
        NewStep();
        SendAway(s);
        return;
    case Stage::Gone:
        Gone(s, "join-mid");
        return;
    case Stage::Rejoin:
        if (!s.HasPeerConn(1) || s.peerGenerationForSlot(1) == g_firstLife) return;
        NewStep();
        To(Stage::Mid);
        return;
    case Stage::Mid:
        if (s.IsSlotWorldReady(1)) {
            UE_LOGI("pc-power-drill: the joiner's world is ready (host tracker p15=%d p315=%d, isOpened=%d)",
                    v.tracker.FirstPending(), v.tracker.SecondPending(), v.power.isOpened);
            To(Stage::Ready);
            return;
        }
        // At the end of every chain the next one starts, so the joiner arrives while one is in flight.
        if (Settled(v)) PressStartsChain(v, "join-mid");
        return;
    case Stage::Ready:
        if (!ReadyOrBound(s, "join-mid: the joiner's ready word")) return;
        State().leaveAsked = false;
        To(Stage::Settle2);
        return;
    case Stage::Settle2:
        if (!Settled(v)) {
            Bound("join-mid: the host's computer at rest");
            return;
        }
        // The arm ends on a known value: a computer the chains left off is pressed once more, to on.
        if (!v.power.isOpened) {
            PressStartsChain(v, "join-mid");
            return;
        }
        Ask(s, v);
        To(Stage::Report2);
        return;
    case Stage::Report2: {
        const Answer& a = State().answer;
        if (!a.in) {
            Bound("join-mid: the joiner's answer");
            return;
        }
        const bool host = v.power.isOpened;
        if (!a.hostKnown || !a.firstChain) {
            Finish(RV::Outcome::Invalid, "join-mid: the joiner's first level said no chain in flight (arrived %d)",
                   a.hostKnown);
            return;
        }
        To(Stage::Done);
        Finish(host && a.opened ? RV::Outcome::Pass : RV::Outcome::Fail,
               "join-mid: host isOpened=%d, the joiner %d, expected 1; its first level said a chain; its presses %u, "
               "shortened %u", host, a.opened, a.presses, a.shortened);
        return;
    }
    default: return;
    }
}

void AloneTick(coop::net::Session& s) {
    const LP::View v = LP::Read();
    if (g_stage == Stage::Start &&
        (!coop::host_world_settle::Settled() || !coop::players::Registry::Get().Local() || !v.computer ||
         !v.watching))
        return;  // the boot is the rig's to watch
    if (s.connectedPeerCount() != 0 || s.pendingPeerCount() != 0) {
        Finish(RV::Outcome::Invalid, "alone: a peer is in the session");
        return;
    }
    if (g_stage != Stage::Start && !Settled(v)) {
        Bound("alone: the computer at rest");
        return;
    }
    switch (g_stage) {
    case Stage::Start:
        NewStep();
        if (v.power.isOpened && !Press(kPowerAction)) return;
        To(Stage::Off);
        return;
    case Stage::Off:
        if (v.power.isOpened) {
            Finish(RV::Outcome::Invalid, "alone: the computer did not come to rest off");
            return;
        }
        NewStep();
        g_sentBase = v.session.sent;
        if (Press(kPowerAction)) To(Stage::OnDone);
        return;
    case Stage::OnDone:
        g_first = v.power.isOpened;
        if (!g_first) {
            Finish(RV::Outcome::Fail, "alone: the press on left the computer off; armed +%u", ArmedSince());
            return;
        }
        UE_LOGI("pc-power-drill: PASS alone: on");
        if (Press(kPowerAction)) To(Stage::OffDone);
        return;
    case Stage::OffDone: {
        const PI::Counts c = PI::CountsNow();
        const uint32_t armed = ArmedSince();
        const uint32_t levels = v.session.sent - g_sentBase;
        const bool pass = !v.power.isOpened && armed == 2 && RefusedSince() == 0 && c.asked == 0 &&
                          c.queueHigh == 0 && c.sent == 0 && levels == 0;
        To(Stage::Done);
        Finish(pass ? RV::Outcome::Pass : RV::Outcome::Fail,
               "alone: on then %s; armed +%u (expected 2), refused +%llu, asked %llu, queue high %llu, requests sent "
               "%llu, levels sent %u (each expected 0)", v.power.isOpened ? "on" : "off", armed,
               static_cast<unsigned long long>(RefusedSince()), static_cast<unsigned long long>(c.asked),
               static_cast<unsigned long long>(c.queueHigh), static_cast<unsigned long long>(c.sent), levels);
        return;
    }
    default: return;
    }
}

}  // namespace coop::dev::laptop_power_drill::detail::host
