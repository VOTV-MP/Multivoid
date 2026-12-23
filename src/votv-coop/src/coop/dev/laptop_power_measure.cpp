// coop/dev/laptop_power_measure.cpp -- see coop/dev/laptop_power_measure.h.

#include "coop/dev/laptop_power_measure.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/laptop_power.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/appliance.h"
#include "ue_wrap/devices/power_control.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::laptop_power_measure {
namespace {

namespace LP = coop::laptop_power;
namespace L  = ue_wrap::laptop;
namespace PC = ue_wrap::power_control;
namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "laptop_power_measure";
constexpr DM::Tag     kMarker = DM::Tag::kLaptopPower;
constexpr uint8_t     kPowerAction = 8;  // actionOptionIndex's power button
constexpr int         kLightBit = 4;     // the panel's light breaker
constexpr uint64_t    kBoundMs = 60000;  // a failure bound, never a wait: it only says INVALID
constexpr uint64_t    kRateMs = 5000;    // the window the call rate is read over

// A marker's token: the word in the top byte, its argument below. The client says Ready (its reading a), Entry (one
// followed call) and Rest (its computer rests where the host asked); the host says Ask.
enum class Word : uint32_t { Ready = 1, Entry, Rest, Ask };

enum class Step : uint8_t {
    WaitClient, Rest, Normalise, PressOn, PressOff, Rate, BootFirst, ThrowFirst, Dark, Light, FirstDone,
    BootSecond, WaitSecond, SecondDone, End, Done
};
const char* StepName(Step s) {
    switch (s) {
    case Step::WaitClient: return "a: waiting for the client's reading";
    case Step::Rest:       return "waiting for both computers to rest";
    case Step::Normalise:  return "turning the computer off";
    case Step::PressOn:    return "b: the press on";
    case Step::PressOff:   return "b: the press off";
    case Step::Rate:       return "c: the idle rate";
    case Step::BootFirst:  return "d1: the boot's press";
    case Step::ThrowFirst: return "d1: the breaker in the first delay";
    case Step::Dark:       return "d: the computer losing power";
    case Step::Light:      return "d: the computer getting power back";
    case Step::FirstDone:  return "d1: back to off";
    case Step::BootSecond: return "d2: the boot's press";
    case Step::WaitSecond: return "d2: the second delay";
    case Step::SecondDone: return "d2: back to off";
    default:               return "the end";
    }
}

bool Enabled() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::laptop_power_measure);
    return s;
}

bool g_host = false;
const char* Role() { return g_host ? "host" : "client"; }

// ---- the followed entries --------------------------------------------------------------------------------

int      g_section = 0;         // host: 1 = d1, 2 = d2, 0 = outside them
std::string g_order[2][2];      // [d1, d2][host, client] the entries in order
uint32_t g_rewritten[2] = {};   // [host, client] followed calls whose frame held another entry at POST
int      g_deepest[2] = {};     // [host, client] the deepest followed call
std::vector<uint32_t> g_toTell; // client: the Entry words not sent yet

void Append(std::string& order, int32_t entry) {
    if (!order.empty()) order += ',';
    order += std::to_string(entry);
}

void Note(int peer, int32_t entry, int depth, bool rewritten) {
    if (rewritten) ++g_rewritten[peer];
    if (depth > g_deepest[peer]) g_deepest[peer] = depth;
    if (g_section) Append(g_order[g_section - 1][peer], entry);
}

// Called from the lane's POST, inside the VM's call: it logs and queues, and sends nothing there.
void OnFollowed(const LP::Followed& f) {
    UE_LOGI("laptop-power-measure: %s entry carried=%d (read at PRE) frame_at_post=%d depth=%d powered %d>%d "
            "isOpened %d>%d anim %d>%d tracker p15=%d p315=%d level chain=%d target=%d",
            Role(), f.entry, f.frameEntryAtPost, f.depth, f.before.powered, f.after.powered, f.before.isOpened,
            f.after.isOpened, f.before.anim, f.after.anim, f.tracker.FirstPending(), f.tracker.SecondPending(), f.level.chain,
            f.level.target);
    const bool rewritten = f.frameEntryAtPost != f.entry;
    if (rewritten || f.depth > 1)
        UE_LOGI("laptop-power-measure: %s NESTED: entry %d at depth %d, the frame showed %d after it", Role(),
                f.entry, f.depth, f.frameEntryAtPost);
    if (g_host) {
        Note(0, f.entry, f.depth, rewritten);
        return;
    }
    const uint32_t arg = (static_cast<uint32_t>(f.entry) & 0xFFFF) |
                         (static_cast<uint32_t>(f.depth < 15 ? f.depth : 15) << 16) | (rewritten ? 1u << 20 : 0u);
    g_toTell.push_back((static_cast<uint32_t>(Word::Entry) << 24) | arg);
}

// ---- reading a ----------------------------------------------------------------------------------------------

// beginplayTurnOn+1 in bits 0-1, then powered, isOpened, anim, and whether entry 769 ran.
uint32_t PackReading(const LP::View& v) {
    return static_cast<uint32_t>(v.power.beginplayTurnOn + 1) | (v.power.powered ? 4u : 0u) |
           (v.power.isOpened ? 8u : 0u) | (v.power.anim ? 16u : 0u) | (v.counts.autoPress ? 32u : 0u);
}

std::string ReadingText(uint32_t bits) {
    char out[96];
    std::snprintf(out, sizeof(out), "beginplayTurnOn=%d powered=%d isOpened=%d anim=%d ran769=%d",
                  static_cast<int>(bits & 3) - 1, (bits >> 2) & 1, (bits >> 3) & 1, (bits >> 4) & 1, (bits >> 5) & 1);
    return out;
}

// ---- state ----------------------------------------------------------------------------------------------------

uint32_t g_read = 0;            // the markers consumed
bool     g_ready = false;       // client: its reading went; host: the client's arrived
uint32_t g_clientReading = 0;
uint32_t g_hostReading = 0;
// client: the Ask it has not answered
bool     g_askOpen = false;
uint32_t g_askSeq = 0;
bool     g_askOpened = false;
// host
Step     g_step = Step::WaitClient;
Step     g_next = Step::Done;   // where Rest goes on to
int      g_expect = -1;         // Rest: the isOpened both must rest on, -1 = either
uint32_t g_seq = 0, g_restedSeq = 0;
bool     g_asked = false;
uint64_t g_stepAt = 0;          // 0 until the step's bound has something to run from
bool     g_thrown = false;      // the breaker is off by this drill
bool     g_stopped = false;
uint64_t g_rateCalls = 0;
uint64_t g_rateAt = 0;
double   g_rate = 0.0;
int      g_dark = 0;            // which delay the breaker was thrown in (1 or 2)

void Go(Step s) {
    g_step = s;
    g_stepAt = ::GetTickCount64();
    g_asked = false;
    UE_LOGI("laptop-power-measure: step: %s", StepName(s));
}

// Go to Rest: both computers come to rest on `expect` (-1: wherever the host's is), then `next`.
void RestThen(int expect, Step next) {
    g_expect = expect;
    g_next = next;
    Go(Step::Rest);
}

void* Player() { return coop::players::Registry::Get().Local(); }

bool Breaker(bool& on) {
    uint8_t mask = 0;
    if (!PC::EnsureResolved() || !PC::ReadPress(PC::Panel(), mask)) return false;
    on = (mask & (1u << kLightBit)) != 0;
    return true;
}

bool PressBreaker() { return PC::PressLever(PC::Panel(), Player(), kLightBit); }

void Invalid(const std::string& why) {
    if (g_stopped) return;
    g_stopped = true;
    bool on = false;
    if (g_thrown && Breaker(on) && !on) PressBreaker();
    g_thrown = false;
    const std::string step = g_step == Step::Rest ? std::string(StepName(g_step)) + " before " + StepName(g_next)
                                                  : std::string(StepName(g_step));
    RV::Say(kTag, RV::Outcome::Invalid, "%s: %s", step.c_str(), why.c_str());
}

// The game's own press, as a player's use dispatches it; accepted exactly when it armed the first node.
bool Press() {
    void* const computer = L::Instance();
    if (!computer || !Player() || !ue_wrap::appliance::CallAction(computer, Player(), kPowerAction)) {
        Invalid("the power button's press did not run");
        return false;
    }
    const LP::View v = LP::Read();
    UE_LOGI("laptop-power-measure: host pressed (isOpened=%d powered=%d), tracker p15=%d p315=%d", v.power.isOpened,
            v.power.powered, v.tracker.FirstPending(), v.tracker.SecondPending());
    if (!v.tracker.FirstPending()) {
        Invalid("the press armed nothing on the host's computer");
        return false;
    }
    return true;
}

// Throw the light breaker or put it back, and say the panel took the press.
bool Flip(bool wantOn) {
    bool on = false;
    if (!Breaker(on)) {
        Invalid("the power panel does not read");
        return false;
    }
    if (on == wantOn || !PressBreaker() || !Breaker(on) || on != wantOn) {
        Invalid(wantOn ? "the light breaker did not come back on" : "the light breaker did not go off");
        return false;
    }
    g_thrown = !wantOn;
    UE_LOGI("laptop-power-measure: host %s the light breaker", wantOn ? "restored" : "threw");
    return true;
}

bool Resting(const LP::View& v) { return v.computer && !v.tracker.InFlight() && !v.power.anim; }

// Both computers rest: the host's by its own tracker, the client's by its word for the host's value.
bool BothRest(coop::net::Session& s, const LP::View& v) {
    if (!Resting(v)) return false;
    if (!g_asked) {
        g_asked = true;
        ++g_seq;
        const uint32_t arg = (g_seq << 1) | (v.power.isOpened ? 1u : 0u);
        DM::Send(s, kMarker, (static_cast<uint32_t>(Word::Ask) << 24) | (arg & 0xFFFFFF));
        return false;
    }
    return g_restedSeq == g_seq;
}

void SayOrder(int section) {
    UE_LOGI("laptop-power-measure: reading d%d: host %s | client %s", section, g_order[section - 1][0].c_str(),
            g_order[section - 1][1].c_str());
}

void SayVerdict() {
    const uint32_t h = g_hostReading, c = g_clientReading;
    char a[160];
    std::snprintf(a, sizeof(a), "a H tbt=%d p=%u o=%u an=%u 769=%u C tbt=%d p=%u o=%u an=%u 769=%u",
                  static_cast<int>(h & 3) - 1, (h >> 2) & 1, (h >> 3) & 1, (h >> 4) & 1, (h >> 5) & 1,
                  static_cast<int>(c & 3) - 1, (c >> 2) & 1, (c >> 3) & 1, (c >> 4) & 1, (c >> 5) & 1);
    RV::Say(kTag, RV::Outcome::Pass,
            "%s; b rewritten/deepest H %u/%d C %u/%d; c %.1f/s; d1 H %s C %s; d2 H %s C %s", a, g_rewritten[0],
            g_deepest[0], g_rewritten[1], g_deepest[1], g_rate, g_order[0][0].c_str(), g_order[0][1].c_str(),
            g_order[1][0].c_str(), g_order[1][1].c_str());
}

// ---- the words ------------------------------------------------------------------------------------------------

void Drain() {
    for (uint32_t count = DM::Count(kMarker); g_read < count; ++g_read) {
        const uint32_t token = DM::TokenAt(kMarker, g_read);
        const Word word = static_cast<Word>(token >> 24);
        const uint32_t arg = token & 0xFFFFFF;
        if (g_host) {
            if (word == Word::Ready) {
                g_ready = true;
                g_clientReading = arg;
            } else if (word == Word::Entry) {
                Note(1, static_cast<int32_t>(arg & 0xFFFF), static_cast<int>((arg >> 16) & 0xF), (arg >> 20) & 1);
            } else if (word == Word::Rest) {
                g_restedSeq = arg;
            }
        } else if (word == Word::Ask) {
            g_askOpen = true;
            g_askSeq = arg >> 1;
            g_askOpened = (arg & 1) != 0;
        }
    }
}

// ---- the two halves ---------------------------------------------------------------------------------------------

void TellEntries(coop::net::Session& s) {
    for (const uint32_t token : g_toTell) DM::Send(s, kMarker, token);
    g_toTell.clear();
}

void ClientTick(coop::net::Session& s) {
    if (!g_ready) {
        if (!coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        const LP::View v = LP::Read();
        if (!v.computer) return;
        if (!v.watching) {
            g_stopped = true;
            RV::Say(kTag, RV::Outcome::Invalid, "the client's watch on the computer's graph is not live");
            return;
        }
        const uint32_t bits = PackReading(v);
        UE_LOGI("laptop-power-measure: reading a: client %s (graph calls %llu)", ReadingText(bits).c_str(),
                static_cast<unsigned long long>(v.counts.calls));
        TellEntries(s);  // the load's entries too: a nested press would be among them
        g_ready = DM::Send(s, kMarker, (static_cast<uint32_t>(Word::Ready) << 24) | bits);
        return;
    }
    TellEntries(s);  // in order: the entries go before the Rest that closes their step
    if (!g_askOpen) return;
    const LP::View v = LP::Read();
    if (!Resting(v) || v.power.isOpened != g_askOpened) return;
    g_askOpen = false;
    DM::Send(s, kMarker, (static_cast<uint32_t>(Word::Rest) << 24) | (g_askSeq & 0xFFFFFF));
}

void HostTick(coop::net::Session& s) {
    const LP::View v = LP::Read();
    const uint64_t now = ::GetTickCount64();
    if (g_step == Step::WaitClient) {
        // The bound runs from the client's world-ready: the boot before it is the rig's to watch.
        if (g_stepAt == 0 && s.IsSlotWorldReady(1)) g_stepAt = now;
        if (g_stepAt == 0) return;
    }
    if (now - g_stepAt > kBoundMs) {
        char why[160];
        std::snprintf(why, sizeof(why), "no end in %llu s (host p15=%d p315=%d isOpened=%d anim=%d powered=%d, "
                      "asked the client=%d)", static_cast<unsigned long long>(kBoundMs / 1000), v.tracker.FirstPending(),
                      v.tracker.SecondPending(), v.power.isOpened, v.power.anim, v.power.powered, g_asked);
        Invalid(why);
        return;
    }
    switch (g_step) {
    case Step::WaitClient:
        if (!g_ready || !v.computer) return;
        if (!v.watching) {
            Invalid("the host's watch on the computer's graph is not live");
            return;
        }
        g_hostReading = PackReading(v);
        UE_LOGI("laptop-power-measure: reading a: host %s (graph calls %llu)", ReadingText(g_hostReading).c_str(),
                static_cast<unsigned long long>(v.counts.calls));
        UE_LOGI("laptop-power-measure: reading a: the client said %s", ReadingText(g_clientReading).c_str());
        RestThen(-1, Step::Normalise);
        return;
    case Step::Rest:
        if (!BothRest(s, v)) return;
        if (g_expect >= 0 && static_cast<int>(v.power.isOpened) != g_expect) {
            Invalid(g_expect ? "the computer rested off where the step needed it on"
                             : "the computer rested on where the step needed it off");
            return;
        }
        Go(g_next);
        return;
    case Step::Normalise:
        if (!v.power.isOpened) Go(Step::PressOn);
        else if (Press()) RestThen(0, Step::PressOn);
        return;
    case Step::PressOn:
        if (Press()) RestThen(1, Step::PressOff);
        return;
    case Step::PressOff:
        if (Press()) RestThen(0, Step::Rate);
        return;
    case Step::Rate:
        if (g_rateAt == 0) {
            UE_LOGI("laptop-power-measure: reading b: on and off came to rest; nested press: frames rewritten host "
                    "%u client %u, deepest followed call host %d client %d", g_rewritten[0], g_rewritten[1],
                    g_deepest[0], g_deepest[1]);
            g_rateAt = now;
            g_rateCalls = v.counts.calls;
            return;
        }
        if (now - g_rateAt < kRateMs) return;
        g_rate = static_cast<double>(v.counts.calls - g_rateCalls) * 1000.0 / static_cast<double>(now - g_rateAt);
        UE_LOGI("laptop-power-measure: reading c: %llu calls of the graph in %llu ms idle on the host = %.1f a second",
                static_cast<unsigned long long>(v.counts.calls - g_rateCalls),
                static_cast<unsigned long long>(now - g_rateAt), g_rate);
        Go(Step::BootFirst);
        return;
    case Step::BootFirst: {
        bool on = false;
        if (!Breaker(on) || !on) {
            Invalid("the light breaker is not on to begin with");
            return;
        }
        g_section = 1;
        if (Press()) Go(Step::ThrowFirst);
        return;
    }
    case Step::ThrowFirst:
        if (!v.tracker.FirstPending() || v.tracker.SecondPending()) {
            Invalid("the first delay was over before the breaker could be thrown");
            return;
        }
        g_dark = 1;
        if (Flip(false)) Go(Step::Dark);
        return;
    case Step::Dark:
        if (v.power.powered) return;
        if (g_dark == 1 ? !v.tracker.FirstPending() : !v.tracker.SecondPending()) {
            Invalid("the delay the breaker was thrown in ended before the computer lost power");
            return;
        }
        if (Flip(true)) Go(Step::Light);
        return;
    case Step::Light:
        if (!v.power.powered) return;
        RestThen(-1, g_dark == 1 ? Step::FirstDone : Step::SecondDone);
        return;
    case Step::FirstDone:
        g_section = 0;
        SayOrder(1);
        if (!v.power.isOpened) Go(Step::BootSecond);
        else if (Press()) RestThen(0, Step::BootSecond);
        return;
    case Step::BootSecond:
        g_section = 2;
        if (Press()) Go(Step::WaitSecond);
        return;
    case Step::WaitSecond:
        if (v.tracker.FirstPending()) return;
        if (!v.tracker.SecondPending()) {
            Invalid("the first resume started no second delay");
            return;
        }
        g_dark = 2;
        if (Flip(false)) Go(Step::Dark);
        return;
    case Step::SecondDone:
        g_section = 0;
        SayOrder(2);
        if (!v.power.isOpened) Go(Step::End);
        else if (Press()) RestThen(0, Step::End);
        return;
    case Step::End:
        SayVerdict();
        g_step = Step::Done;
        return;
    case Step::Done:
        return;
    }
}

}  // namespace

void Install(coop::net::Session& session) {
    if (!Enabled()) return;
    g_host = session.role() == coop::net::Role::Host;
    DM::Enable();
    LP::DevSetObserver(&OnFollowed);
}

void Tick(coop::net::Session* session) {
    if (!Enabled() || !session || !session->connected()) return;
    g_host = session->role() == coop::net::Role::Host;
    Drain();
    if (g_stopped) return;
    if (g_host) HostTick(*session);
    else ClientTick(*session);
}

void OnDisconnect() {
    if (!Enabled()) return;
    g_read = DM::Count(kMarker);
    g_ready = g_askOpen = g_asked = g_thrown = g_stopped = false;
    g_step = Step::WaitClient;
    g_next = Step::Done;
    g_stepAt = g_rateAt = g_rateCalls = 0;
    g_rate = 0.0;
    g_section = g_dark = 0;
    g_seq = g_restedSeq = g_askSeq = 0;
    g_clientReading = g_hostReading = 0;
    g_toTell.clear();
    for (auto& section : g_order)
        for (std::string& order : section) order.clear();
    g_rewritten[0] = g_rewritten[1] = 0;
    g_deepest[0] = g_deepest[1] = 0;
}

}  // namespace coop::dev::laptop_power_measure
