// coop/interactables/laptop_power.cpp -- see coop/interactables/laptop_power.h.

#include "coop/interactables/laptop_power.h"

#include "coop/config/config.h"  // [dev] the drill's red arms
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld: no press into a world still loading

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/devices/appliance.h"  // CallAction: a player's interaction dispatch
#include "ue_wrap/facts/function_row.h"

#include <atomic>

namespace coop::laptop_power {
namespace {

namespace L  = ue_wrap::laptop;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowUbergraph, "laptop_power", L"laptop_C", L"ExecuteUbergraph_laptop", Declared);
constexpr int kTagUbergraph = 0x4C505730;  // 'LPW0'

std::atomic<coop::net::Session*> g_session{nullptr};
bool     g_tried = false;
Counts   g_counts;
Observer g_observer = nullptr;

// The session's half, cleared at both disconnect edges.
bool  g_sentValid = false;  // HOST: g_sent is the level last said to the clients
Level g_sent;
bool  g_hostValid = false;  // CLIENT: g_host is the host's level
Level g_host;
bool  g_mark = false;       // an edge asks a client to compare its computer with the host's level
bool  g_saidNoComputer = false, g_saidNoPower = false, g_saidNoChain = false;
Level    g_first;                                  // CLIENT: the first level that arrived
uint32_t g_presses = 0, g_shortened = 0, g_sent_levels = 0;  // for a drill (SessionState)

// This lane's own press in progress, unwound on every path.
int g_applyDepth = 0;
struct ApplyScope {
    ApplyScope() { ++g_applyDepth; }
    ~ApplyScope() { --g_applyDepth; }
    ApplyScope(const ApplyScope&) = delete;
    ApplyScope& operator=(const ApplyScope&) = delete;
};

// The tracker belongs to one computer and is reset only when another is met: a chain in flight stays in flight
// whatever the session does.
ue_wrap::CachedObjRef g_computer;
Tracker               g_tracker;

// A followed call between its PRE and its POST, by the gate's depth: the nested press rewrites the frame's
// EntryPoint inside a call that is still running, so the entry is read at PRE and carried.
struct Before {
    int32_t       entry = -1;  // -1: not a followed call
    L::PowerState power;
};
constexpr int kMaxDepth = 32;
Before          g_before[kMaxDepth];
sg::EntryReader g_entry;

bool Followable(int32_t entry) {
    return entry == kEntryPress || entry == kEntryFirstResume || entry == kEntrySecondResume ||
           entry == kEntryPowerChanged || entry == kEntryAutoPress || entry == kEntryHit;
}

// Hot: the graph runs every frame while a disc slides. An entry the lane does not follow costs the entry compare.
sg::Verdict OnPre(const sg::Call& c) {
    ++g_counts.calls;
    if (c.depth <= 0 || c.depth >= kMaxDepth) return sg::Verdict::Run;
    Before& b = g_before[c.depth];
    const int32_t entry = g_entry.Of(c);
    b.entry = Followable(entry) && L::ReadPowerOf(c.object, b.power) ? entry : -1;
    return sg::Verdict::Run;
}

coop::net::LaptopPowerStatePayload PayloadOf(const Level& level) {
    coop::net::LaptopPowerStatePayload p{};
    p.chain = level.chain;
    p.target = level.target;
    return p;
}

// HOST: the level to every ready client, when it is not the one last said. Said from the watch's exit, so the last
// said level is never behind the computer a joiner's snapshot reads.
void Publish(const Level& level) {
    coop::net::Session* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return;
    if (g_sentValid && g_sent.chain == level.chain && g_sent.target == level.target) return;
    g_sent = level;
    g_sentValid = true;
    const coop::net::LaptopPowerStatePayload p = PayloadOf(level);
    int sent = 0;
    for (int slot = 1; slot < static_cast<int>(coop::net::kMaxPeers); ++slot) {
        if (!s->IsSlotReady(slot)) continue;
        if (s->SendReliableToSlot(slot, coop::net::ReliableKind::LaptopPowerState, &p, sizeof(p))) ++sent;
    }
    g_sent_levels += static_cast<uint32_t>(sent);
    if (sent)
        UE_LOGI("[LAPTOP-POWER] level chain=%u target=%u sent to %d client(s)", static_cast<unsigned>(level.chain),
                static_cast<unsigned>(level.target), sent);
}

// CLIENT: the computer against the host's level. A chain of its own, or an unknown target, waits: a resume or the
// host's next level marks again. Settled on the other value, the computer's own button is pressed: the chain then runs
// as the game's, shortened and silenced when the host's is already over.
void Converge(void* computer) {
    // [dev] the drill's red: the client ignores the host's level.
    static const bool s_redFollow =
        coop::config::ResolveEnum(::coop::config_registry::rows::laptop_power_red) == "follow";
    if (s_redFollow) return;
    if (!computer) {
        if (!g_saidNoComputer) {
            g_saidNoComputer = true;
            UE_LOGI("[LAPTOP-POWER] this world has no base computer to follow the host's");
        }
        return;
    }
    if (InFlight(computer) || g_host.target == kTargetUnknown) return;
    L::PowerState power;
    if (!L::ReadPowerOf(computer, power)) return;
    const bool want = g_host.target != 0;
    if (power.isOpened == want) return;
    if (want && !power.powered) {
        if (!g_saidNoPower) {
            g_saidNoPower = true;
            UE_LOGW("[LAPTOP-POWER] the computer cannot follow: this peer's wall power is off while the host's "
                    "computer is on");
        }
        return;
    }
    const uint32_t armed = g_counts.armed;
    {
        ApplyScope scope;
        ue_wrap::appliance::CallAction(computer, nullptr, kPowerAction);
    }
    if (g_counts.armed == armed) {
        if (!g_saidNoChain) {
            g_saidNoChain = true;
            UE_LOGW("[LAPTOP-POWER] this computer's own press started no chain (target=%d) -- tried again at the next "
                    "edge", want ? 1 : 0);
        }
        return;
    }
    const bool fast = g_host.chain == 0 && L::SkipChainWait(computer);
    ++g_presses;
    if (fast) ++g_shortened;
    UE_LOGI("[LAPTOP-POWER] pressed this computer to follow the host (target=%d, %s)", want ? 1 : 0,
            fast ? "shortened" : "as the game runs it");
}

void OnPost(const sg::Call& c) {
    if (c.depth <= 0 || c.depth >= kMaxDepth) return;
    Before& b = g_before[c.depth];
    if (b.entry < 0) return;
    const int32_t entry = b.entry;
    b.entry = -1;
    L::PowerState after;
    if (!L::ReadPowerOf(c.object, after)) return;
    if (!g_computer.Is(c.object)) {
        g_tracker = {};
        g_computer.Set(c.object);
    }
    switch (entry) {
    case kEntryPress: {
        ++g_counts.press;
        const bool was = g_tracker.FirstPending();
        // [dev] the drill's red: the tracker arms on `anim` after the call alone.
        static const bool s_redArm = coop::config::ResolveEnum(::coop::config_registry::rows::laptop_power_red) == "arm";
        g_tracker.Press(s_redArm ? false : b.power.anim, after.anim);
        if (!was && g_tracker.FirstPending()) ++g_counts.armed;
        break;
    }
    case kEntryFirstResume:
        ++g_counts.firstResume;
        g_tracker.FirstResume(after.powered);
        break;
    case kEntrySecondResume:
        ++g_counts.secondResume;
        g_tracker.SecondResume();
        break;
    case kEntryPowerChanged: ++g_counts.powerChanged; break;  // a chain cut by a blackout still resumes
    case kEntryAutoPress:    ++g_counts.autoPress; break;
    case kEntryHit:
        ++g_counts.hit;
        g_tracker.Hit(b.power.anim);  // read at the PRE: the hit runs nested in the game's damage entry
        break;
    }
    const Level level = LevelOf(g_tracker, after.powered, after.isOpened);
    Publish(level);
    // A client's own edges. Not its press: that would answer the press with a press.
    if (entry == kEntryFirstResume || entry == kEntrySecondResume || entry == kEntryPowerChanged) g_mark = true;
    if (!g_observer) return;
    Followed f;
    f.entry = entry;
    f.frameEntryAtPost = g_entry.Of(c);
    f.depth = c.depth;
    f.before = b.power;
    f.after = after;
    f.tracker = g_tracker;
    f.level = level;
    g_observer(f);
}

bool RunChecks() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("laptop_power selftest FAIL: %s", what);
    };
    auto is = [](const Tracker& t, bool powered, bool opened, int chain, int target) {
        const Level l = LevelOf(t, powered, opened);
        return l.chain == chain && l.target == target;
    };
    {
        Tracker t;
        check(is(t, true, false, 0, 0) && is(t, true, true, 0, 1), "a settled computer's level is isOpened");
        t.Press(false, true);
        check(t.FirstPending() && !t.SecondPending() && is(t, true, false, 1, 1) && is(t, true, true, 1, 0),
              "an accepted press arms the first delay and aims away from isOpened");
        t.FirstResume(true);
        check(!t.FirstPending() && t.SecondPending() && is(t, true, false, 1, 1), "the first resume hands the chain to the second delay");
        t.SecondResume();
        check(!t.InFlight() && is(t, true, true, 0, 1), "the second resume settles the chain");
    }
    {
        Tracker t;
        t.Press(false, false);
        check(!t.InFlight(), "a refused press on an idle computer arms nothing");
        t.Press(false, true);
        t.Press(true, true);
        check(t.FirstPending() && !t.SecondPending(), "a refused press in the first delay arms nothing more");
        t.FirstResume(true);
        t.Press(true, true);
        check(!t.FirstPending() && t.SecondPending(), "a refused press in the second delay arms nothing");
    }
    {
        Tracker t;
        t.Press(false, true);
        check(is(t, false, false, 1, 0), "a blackout in the first delay leaves it in flight, aimed at off");
        t.FirstResume(false);
        check(!t.InFlight() && is(t, false, false, 0, 0), "a first resume without power ends the chain");
        t.Press(false, true);
        t.FirstResume(true);
        check(t.SecondPending() && is(t, true, false, 1, 1), "a first delay that outlived a blackout goes on with the power back");
    }
    {
        Tracker t;
        t.Press(false, true);
        t.FirstResume(true);
        check(is(t, false, false, 1, 0), "a blackout in the second delay leaves it in flight, aimed at off");
        t.SecondResume();
        check(!t.InFlight() && is(t, false, false, 0, 0), "the zombie's resume settles it");
    }
    {
        Tracker t;
        t.Press(false, true);
        t.FirstResume(true);
        t.Press(false, true);
        check(t.FirstPending() && t.SecondPending() && is(t, true, false, 1, kTargetUnknown),
              "a press on a zombie is two nodes and an unknown target");
        t.SecondResume();
        check(t.FirstPending() && !t.SecondPending() && is(t, true, true, 1, 0), "the zombie's resume leaves the press's node");
        t.FirstResume(true);
        t.SecondResume();
        check(!t.InFlight(), "both of its resumes settle it");
    }
    {
        Tracker t;
        t.Press(false, true);
        t.Press(false, true);
        t.FirstResume(true);
        check(!t.FirstPending() && t.SecondPending(), "a press on a pending first delay is the same node: one resume ends it");
    }
    {
        Tracker t;
        t.Press(false, true);
        t.Hit(true);
        check(t.FirstPending() && !t.SecondPending() && is(t, true, false, 1, 1), "a hit in the first delay changes nothing");
    }
    {
        Tracker t;
        t.Press(false, true);
        t.FirstResume(true);
        t.Hit(true);
        check(t.FirstPending() && t.SecondPending() && is(t, true, false, 1, kTargetUnknown),
              "a hit in the second delay arms the first one again");
        t.FirstResume(true);
        check(!t.FirstPending() && t.SecondPending() && is(t, true, false, 1, 1), "the hit's resume leaves the second delay pending");
        t.SecondResume();
        check(!t.InFlight(), "one second resume then settles the chain");
    }
    {
        Tracker t;
        t.Press(false, true);
        t.FirstResume(true);
        t.Hit(true);
        t.SecondResume();
        check(t.FirstPending() && !t.SecondPending() && is(t, true, true, 1, 0), "a second resume ahead of the hit's leaves the hit's node");
        t.FirstResume(true);
        t.SecondResume();
        check(!t.InFlight(), "its two resumes settle it");
    }
    if (pass == total) {
        UE_LOGI("laptop_power selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("laptop_power selftest: %d/%d checks passed", pass, total);
    return false;
}

}  // namespace

Level LevelOf(const Tracker& tracker, bool powered, bool isOpened) {
    Level l;
    l.chain = tracker.InFlight() ? 1 : 0;
    if (tracker.FirstPending() && tracker.SecondPending()) l.target = kTargetUnknown;
    else if (tracker.InFlight() && powered) l.target = isOpened ? 0 : 1;
    else l.target = isOpened ? 1 : 0;
    return l;
}

View Read() {
    View v;
    v.watching = Watching();
    void* const computer = L::Instance();
    v.computer = L::ReadPowerOf(computer, v.power);
    if (g_computer.Is(computer)) v.tracker = g_tracker;
    v.level = LevelOf(v.tracker, v.power.powered, v.power.isOpened);
    v.counts = g_counts;
    v.session = {g_hostValid, g_mark, g_first, g_presses, g_shortened, g_sent_levels};
    return v;
}

// The install pump calls this every tick; past the first call it is a store and one compare.
void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_tried) return;
    g_tried = true;
    const bool placed = L::EnsureResolved() && L::Instance() != nullptr;
    if (sg::WatchName(kRowUbergraph, kTagUbergraph, &OnPre, &OnPost) &&
        sg::NameWatchLive(kRowUbergraph, kTagUbergraph)) {
        UE_LOGI("[LAPTOP-POWER] the watch on the computer's power chain is registered (its computer already placed: "
                "%d)", placed ? 1 : 0);
        return;
    }
    UE_LOGE("[LAPTOP-POWER] the script-body gate refused the watch on the computer's graph -- its power chain is not "
            "followed for the rest of this process");
}

bool Watching() { return g_tried && sg::NameWatchLive(kRowUbergraph, kTagUbergraph); }

bool InFlight(void* computer) { return g_computer.Is(computer) && g_tracker.InFlight(); }

bool Applying() { return g_applyDepth > 0; }

bool SendLevelTo(coop::net::Session& session, uint8_t slot) {
    const View v = Read();
    if (!v.watching || !v.computer) return false;
    const coop::net::LaptopPowerStatePayload p = PayloadOf(v.level);
    if (!session.SendReliableToSlot(slot, coop::net::ReliableKind::LaptopPowerState, &p, sizeof(p))) return false;
    ++g_sent_levels;
    return true;
}

void QueueConnectBroadcastForSlot(int slot) {
    coop::net::Session* s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != coop::net::Role::Host || !L::EnsureResolved()) return;
    if (SendLevelTo(*s, static_cast<uint8_t>(slot)))
        UE_LOGI("[LAPTOP-POWER] connect state -> slot %d", slot);
}

void OnState(const coop::net::LaptopPowerStatePayload& p) {
    g_host.chain = p.chain;
    g_host.target = p.target;
    if (!g_hostValid) g_first = g_host;
    g_hostValid = true;
    g_mark = true;
}

void Tick(coop::net::Session& session) {
    if (!g_mark) return;
    if (session.role() != coop::net::Role::Client || !session.connected() || !g_hostValid || !Watching()) {
        g_mark = false;
        return;
    }
    if (!L::EnsureResolved()) return;  // the mark waits for the class
    // And for this client's own world: a computer of a world not announced in is still loading the host's save.
    // With no computer to ask about, the announce itself is asked.
    void* const computer = L::Instance();
    if (computer ? !coop::net_pump::IsInAnnouncedWorld(computer) : !coop::net_pump::IsWorldSettled()) return;
    g_mark = false;
    Converge(computer);
}

void OnDisconnect(coop::subsystems::DisconnectEdge) {
    g_sentValid = false;
    g_hostValid = false;
    g_mark = false;
    g_saidNoComputer = g_saidNoPower = g_saidNoChain = false;
    g_first = {};
    g_presses = g_shortened = g_sent_levels = 0;
}

// Its caller is the install pump too: run once and kept.
bool RunSelftest() {
    static const bool s_passed = RunChecks();
    return s_passed;
}

void DevSetObserver(Observer observer) { g_observer = observer; }

}  // namespace coop::laptop_power
