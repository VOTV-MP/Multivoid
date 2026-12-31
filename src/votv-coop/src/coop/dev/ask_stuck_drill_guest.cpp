// coop/dev/ask_stuck_drill_guest.cpp -- the guest's side of the held causes: it binds the host's crowbars, takes the
// first, and on the host's word asks for four more, each once the last record is closed, saying how each ended and after
// how long, and whether the host's chat line and switch reached it while the cause was held. After the let-go it asks for
// one more. Under the ready and gate causes no word of the host's reaches it, so the four asks run on its own. The
// switches arm presses two desk lamps first, waits for both asks to be given up, and then makes one take.

#include "ask_stuck_drill_detail.h"

#include "coop/comms/chat_feed.h"
#include "coop/dev/prop_act_drill.h"  // MirrorGatherable
#include "coop/net/host_arrivals.h"
#include "coop/net/session.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/props/prop_act_request.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/cached_obj_ref.h"

namespace coop::dev::ask_stuck_drill::detail {

bool GuestWorldStands() {
    return coop::net_pump::HasAnnouncedWorldReady() && !coop::join_progress::Active() &&
           coop::join_membership_sweep::HasLoadTailQuiesced() && Me();
}

bool CopyTakeable(uint32_t eid, bool hold) {
    namespace PAD = coop::dev::prop_act_drill::detail;
    return PAD::MirrorGatherable(CopyOf(eid), hold ? PAD::Verb::Hold : PAD::Verb::Pocket);
}

namespace {

namespace RQ = coop::prop_act_request;

enum class St { Setup, Bind, Lamps, Asking, WaitGo, WaitLetGo, WaitAfter, Over };

St g_st = St::Setup;
uint64_t g_since = 0;                  // the step's start, for its bound
uint32_t g_eid[kSlots] = {};           // [0] is the box, 0 outside the contents arm; the lamps last
size_t g_expiredAtLamps = 0;           // the asks given up before the lamps were pressed
coop::net::HostArrivals g_atPress;     // what had come from the host when the open ask was made
uint32_t g_switchHash = 0;
int g_index = 0;                       // the ask under way
bool g_heldCommits = false;
ue_wrap::CachedObjRef g_switch;
bool g_watching = false;               // the chat line and the switch are watched
bool g_chatCame = false, g_worldCame = false;
int g_groupStart = -1;
uint32_t g_chatRevision = 0;
uint64_t g_askStart = 0;               // when the second ask was made

void Go(St st) {
    g_st = st;
    g_since = Now();
}

bool Late(uint64_t bound = kBoundMs) { return g_since && Now() - g_since > bound; }

void Missing(Miss what) {
    g_st = St::Over;
    Invalid(what);
}

void Observe() {
    if (!g_watching) return;
    if (!g_chatCame) {
        const uint32_t revision = coop::chat_feed::Revision();
        if (revision != g_chatRevision) {
            g_chatRevision = revision;
            if (ChatHere()) {
                g_chatCame = true;
                Fact("guest: chat came %llu ms after the second ask",
                     static_cast<unsigned long long>(Now() - g_askStart));
            }
        }
    }
    if (!g_worldCame && g_groupStart >= 0) {
        const int on = GroupOn(g_switch.Get());
        if (on >= 0 && on != g_groupStart) {
            g_worldCame = true;
            Fact("guest: world came %llu ms after the second ask (the group %d -> %d)",
                 static_cast<unsigned long long>(Now() - g_askStart), g_groupStart, on);
        }
    }
}

// The game's own take of the ask's prop; the watch on it asks the host and cancels it.
void Press(int index) {
    const int slot = SlotOfAsk(index);
    g_index = index;
    if (index == kFirstAsk) g_askStart = Now();
    g_atPress = coop::net::ArrivalsFromHost();
    const Miss miss = TakePress(g_eid[slot], slot == kBoxIndex);
    if (miss != Miss::None) return Missing(miss);
    if (index >= kFirstAsk && index <= kLastAsk) Send(Word::AskMade, static_cast<uint32_t>(index));
    Go(St::Asking);
}

// The open ask ended: said, reported, and the next step taken.
void Finish(const Ended& e) {
    char how[64];
    DescribeEnd(e, how, sizeof(how));
    Fact("guest: ask %d eid %u -> %s after %llu ms", g_index, g_eid[SlotOfAsk(g_index)], how,
         static_cast<unsigned long long>(e.ms));
    if (g_index == 1) {
        Send(Word::Baseline, static_cast<uint32_t>(e.end));
        return Go(St::WaitGo);
    }
    Send(Word::AskEnd, AskEndArg(g_index, e.end, e.ms));
    const int lastAsk = LastAskOf(CurrentArm());
    // Not the first: what the host sent just ahead of the gate may still come behind its press.
    if (CurrentArm() == Arm::Gate && e.end == End::Waited && g_index > kFirstAsk && g_index <= lastAsk) {
        const coop::net::HostArrivals now = coop::net::ArrivalsFromHost();
        const uint32_t other = (now.ordered - g_atPress.ordered) - (now.joinOwn - g_atPress.joinOwn);
        Send(Word::Arrived, ArrivedArg(g_index, other, now.fast - g_atPress.fast));
    }
    if (g_index < lastAsk) return Press(g_index + 1);
    if (g_index == lastAsk) {
        Observe();
        const char* const chat = g_chatCame ? "came" : "held";
        const char* const world = g_groupStart < 0 ? "unread" : g_worldCame ? "came" : "held";
        Fact("guest: chat=%s world=%s", chat, world);
        Send(Word::AsksDone);
        return Go(St::WaitLetGo);
    }
    g_st = St::Over;
}

void Words() {
    Word w{};
    uint32_t a = 0;
    while (g_st == St::Setup && NextWord(w, a)) {
        if (ReadPair(Word::PropLow, w, a, g_eid)) continue;
        if (w == Word::Switch) g_switchHash = a;
        else if (w == Word::Prepare) return Go(St::Bind);
    }
}

// Every copy stands, takeable: not parked by the host's drive, and a crowbar passes the game's own gather test.
void Bind() {
    if (!GuestWorldStands()) {
        if (Late()) Missing(Miss::NoCopy);
        return;
    }
    for (int i = kBoxIndex; i <= kProps; ++i) {
        if (i == kBoxIndex && CurrentArm() != Arm::Contents) continue;
        if (!CopyTakeable(g_eid[i], i == kBoxIndex)) {
            if (Late()) Missing(Miss::NoCopy);
            return;
        }
    }
    for (int i = kFirstLamp; CurrentArm() == Arm::Switches && i < kSlots; ++i) {
        if (!CopyOf(g_eid[i])) {
            if (Late()) Missing(Miss::NoCopy);
            return;
        }
    }
    g_switch.Set(SwitchOfHash(g_switchHash));
    Fact("guest: every copy stands; the light switch %s", g_switch.Get() ? "found" : "not found (world unread)");
    Press(1);
}

// The ask a press of this lamp made, still waiting for its answer.
bool LampAsked(uint32_t eid) {
    return RQ::NewestWanted(static_cast<uint8_t>(coop::net::PropActFamily::Switch), eid) != nullptr;
}

// The switches arm's two asks of a HostRun family, one on each lamp so that neither supersedes the other: the lamp's own
// use, which the watch cancels and asks of the host.
void PressLamps() {
    g_expiredAtLamps = RQ::dev::ExpiredPending();
    for (int i = kFirstLamp; i < kSlots; ++i) {
        if (!PressLamp(CopyOf(g_eid[i]))) return Missing(Miss::VerbDidNotRun);
        if (!LampAsked(g_eid[i])) return Missing(Miss::LampNotAsked);
    }
    Send(Word::LampsAsked);
    Go(St::Lamps);
}

// Both lamp asks were given up when their waits ran out; then the one take under the cause.
void AwaitLamps() {
    if (RQ::dev::ExpiredPending() >= g_expiredAtLamps + kLamps && !LampAsked(g_eid[kFirstLamp]) &&
        !LampAsked(g_eid[kFirstLamp + 1])) {
        Fact("guest: both lamp asks were given up");
        return Press(kFirstAsk);
    }
    if (Late()) Missing(Miss::AskNeverClosed);
}

// The host's Go: the guest's own cause, the watches, the ready word and the second ask behind it.
void Start() {
    if (CurrentArm() == Arm::Reservation) {
        RQ::dev::HoldCommits(true);
        g_heldCommits = true;
    }
    g_watching = true;
    g_groupStart = GroupOn(g_switch.Get());
    g_chatRevision = coop::chat_feed::Revision();
    Send(Word::Ready);
    if (CurrentArm() == Arm::Switches) return PressLamps();
    Press(kFirstAsk);
}

void WaitWord(Word want) {
    Word w{};
    uint32_t a = 0;
    while (NextWord(w, a)) {
        if (w != want) continue;
        if (want == Word::Go) return Start();
        if (want == Word::LetGo) {
            if (g_heldCommits) {
                RQ::dev::ReleaseHeldCommits();
                RQ::dev::HoldCommits(false);
                g_heldCommits = false;
            }
            Send(Word::Released);
            return Go(St::WaitAfter);
        }
        return Press(kAfterAsk);
    }
    if (Late()) Missing(Miss::GuestSilent);
}

}  // namespace

void GuestTick(coop::net::Session&) {
    Observe();
    switch (g_st) {
    case St::Setup:
        if (!g_since) g_since = Now();
        Words();
        if (g_st == St::Setup && Late(kJoinBoundMs)) Missing(Miss::GuestSilent);
        return;
    case St::Bind: return Bind();
    case St::Lamps: return AwaitLamps();
    case St::Asking: {
        Ended e;
        Miss miss{};
        if (!TakePoll(e, miss)) {
            if (Late()) Missing(Miss::AskNeverClosed);
            return;
        }
        if (miss != Miss::None) return Missing(miss);
        return Finish(e);
    }
    case St::WaitGo: return WaitWord(Word::Go);
    case St::WaitLetGo: return WaitWord(Word::LetGo);
    case St::WaitAfter: return WaitWord(Word::After);
    case St::Over: return;
    }
}

void GuestReset() {
    if (g_heldCommits) RQ::dev::HoldCommits(false);
    g_heldCommits = false;
    g_st = St::Setup;
    g_since = 0;
    for (auto& e : g_eid) e = 0;
    g_expiredAtLamps = 0;
    g_atPress = {};
    g_switchHash = 0;
    g_index = 0;
    g_switch.Set(nullptr);
    g_watching = g_chatCame = g_worldCame = false;
    g_groupStart = -1;
    g_chatRevision = 0;
    g_askStart = 0;
}

}  // namespace coop::dev::ask_stuck_drill::detail
