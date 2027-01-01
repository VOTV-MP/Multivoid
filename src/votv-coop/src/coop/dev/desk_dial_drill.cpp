// coop/dev/desk_dial_drill.cpp -- see coop/dev/desk_dial_drill.h.
//
// The desk (analogDScreenTest_C) integrates DL_poFilterOffset by DL_poFilterSpeed each tick while the dial's filter is on,
// and each notch of the wheel on a dial adds a step to its speed (addFilterParam). The drill writes the speed as a notch
// does, so desk_input_sync sees a player's turn. The polarity dial is turned, not the frequency dial: the desk wraps it
// instead of clamping it at a bound, so a turn never ends on a stop that would hide an offset's difference. The speed step
// is large so that the lag the stop's handoff exists to remove (a frame or two of the host's own integration) is tens of
// degrees, never a rounding of the compare.
//
// Every step is on an event: the host starts the legs once its clients are in its world and its dial's filters are on
// (it says `start` in the lobby chat); each client's turn ends at its own speed reading 0 and says so; the host judges at
// that line and answers. Pacing between notches is the stimulus and waits on nothing; the bound is INVALID's alone.

#include "coop/dev/desk_dial_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/interactables/desk_input_sync.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/console_desk.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace coop::dev::desk_dial_drill {
namespace {

namespace CD = ue_wrap::console_desk;
namespace DC = coop::dev::drill_chat;
using coop::rig_verdict::Outcome;

enum class Arm : uint8_t { Off, Turn, Same, Left };

Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::desk_dial_drill);
        return v == "turn" ? Arm::Turn : v == "same" ? Arm::Same : v == "left" ? Arm::Left : Arm::Off;
    }();
    return a;
}

const char* Tag() {
    return ArmOf() == Arm::Turn ? "desk-dial-turn" : ArmOf() == Arm::Same ? "desk-dial-same" : "desk-dial-left";
}

constexpr int      kNotches = 6;           // one turn: this many notches of kStep, and as many back
constexpr float    kStep = 300.f;          // degrees a second one notch adds to the speed
constexpr uint64_t kNotchGapMs = 80;       // between two notches of a turn
constexpr uint64_t kHoldMs = 320;          // at the top of a turn, before it goes back
constexpr int      kCycles = 3;            // `turn`: the turns, each judged; no run of luck in the lag passes them all
constexpr float    kRestEps = 0.01f;       // a speed this near 0 is at rest
constexpr float    kSpeedEps = 0.5f;       // a speed this near the holder's is the holder's
constexpr float    kOffsetEps = 0.5f;      // an offset this near the stopped one is where the dial stopped (degrees)
constexpr uint64_t kBoundMs = 300000;      // INVALID's bound: no verdict said by then
constexpr float    kHolderSpeed = kStep * kNotches;
constexpr float    kNudge = 0.25f;         // `same`: the holder's small notches while it holds the dial; under kSpeedEps
constexpr uint64_t kLeftMs = 4000;         // `left`: how long a dial is left turning before the second client takes it

// The lines the peers say to each other in the lobby chat. Each is unique in a session, since the chat's echo is
// matched by its text.
constexpr const char* kLineStart = "desk-dial: start";
constexpr const char* kLineAUp = "desk-dial: a up";
constexpr const char* kLineBOk = "desk-dial: b ok";
constexpr const char* kLineHostTurned = "desk-dial: host turned";
constexpr const char* kPrefixBTook = "desk-dial: b took it speed=";
constexpr const char* kPrefixBTook2 = "desk-dial: b took it again speed=";
constexpr const char* kPrefixASees = "desk-dial: a sees speed=";
constexpr const char* kPrefixBTurned = "desk-dial: b turned speed=";
constexpr const char* kPrefixAStopped = "desk-dial: a stopped po=";
constexpr const char* kPrefixBSettled = "desk-dial: b settled speed=";
std::string StoppedPrefix(int c) { return "desk-dial: stopped " + std::to_string(c) + " po="; }
std::string OkLine(int c) { return "desk-dial: cycle " + std::to_string(c) + " ok"; }

uint64_t NowMs() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

bool ReadDesk(CD::Scalars& sc) { return CD::EnsureResolved() && CD::Instance() && CD::ReadScalars(sc); }

// The dial's two filters on, as the buttons' own toggle leaves them (and painted).
bool FiltersOn() {
    CD::Scalars sc;
    if (!ReadDesk(sc)) return false;
    sc.dlActiveFrFilter = true;
    sc.dlActivePoFilter = true;
    return CD::WriteScalars(sc, CD::kPaintToggles);
}

// One notch of the wheel: the dial's speed moved by `by`, as addFilterParam adds a step.
bool Notch(float by) {
    CD::Scalars sc;
    if (!ReadDesk(sc)) return false;
    sc.dlPoFilterSpeed += by;
    return CD::WriteScalars(sc, CD::kPaintNone);
}

// `d` degrees folded to -180..180: the polarity wraps at 360.
float Fold(float d) {
    d = std::fmod(d, 360.f);
    return d > 180.f ? d - 360.f : d < -180.f ? d + 360.f : d;
}

bool ParseFloat(const std::string& rest, float& out) {
    char* end = nullptr;
    out = std::strtof(rest.c_str(), &end);
    return end != rest.c_str();
}

// The notches of one turn, paced: `Begin`, then `Tick` each pump tick; true on the tick the last one fired.
struct Turn {
    int      left = 0;
    float    by = 0.f;
    uint64_t nextAt = 0;
    void Begin(float perNotch) {
        by = perNotch;
        left = kNotches;
        nextAt = NowMs();
    }
    bool Tick() {
        bool last = false;
        while (left > 0 && NowMs() >= nextAt) {
            if (!Notch(by)) return false;
            --left;
            nextAt += kNotchGapMs;
            last = left == 0;
        }
        return last;
    }
};

uint64_t g_armedMs = 0;
bool     g_armedChat = false;  // the chat history is armed: a line said before the first read is kept
bool     g_over = false;   // this peer's end is said
Turn     g_turn;

// This peer's own ending: INVALID by the bound, said once.
void CheckBound(const char* who) {
    if (g_over || NowMs() - g_armedMs <= kBoundMs) return;
    g_over = true;
    coop::rig_verdict::Say(Tag(), Outcome::Invalid, "%s: no verdict in %llu s", who,
                           static_cast<unsigned long long>(kBoundMs / 1000));
}

// ---- the host ---------------------------------------------------------------------------------------------------

enum class HPh : uint8_t { Setup, Cycle, BTurned, AStopped, BSettled, BTook, ASees, HostTurn, BTook2 };
HPh g_hph = HPh::Setup;
int g_cycle = 0;
bool g_filtersAsked = false;

// The host's verdict, then its DONE line. `fmt` takes at most two %f of the doubles given.
void HostEnd(Outcome outcome, const char* fmt, double a = 0.0, double b = 0.0) {
    g_over = true;
    coop::rig_verdict::Say(Tag(), outcome, fmt, a, b);
    UE_LOGI("desk-dial: DONE on host");
}

// The host's dial and its filters ready: it says `start`. False until it did.
bool HostSetup(coop::net::Session& s) {
    const int clients = ArmOf() == Arm::Turn ? 1 : 2;
    for (int slot = 1; slot <= clients; ++slot)
        if (!s.IsSlotWorldReady(slot)) return false;
    if (!g_armedChat) {
        g_armedChat = true;
        DC::SeenHas(kLineStart);  // arms the chat history before the first line a client says
    }
    CD::Scalars sc;
    if (!ReadDesk(sc)) return false;
    if (!sc.dlActiveFrFilter || !sc.dlActivePoFilter) {
        if (!g_filtersAsked) {
            g_filtersAsked = true;
            UE_LOGI("[DESK-DIAL] the host switches both filters on (ok=%d)", FiltersOn() ? 1 : 0);
        }
        return false;  // read back on the next tick
    }
    if (std::fabs(sc.dlPoFilterSpeed) > kRestEps) {
        HostEnd(Outcome::Invalid, "the polarity dial is not at rest at the start (speed %.3f)", sc.dlPoFilterSpeed);
        return false;
    }
    DC::Say(kLineStart);
    UE_LOGI("[DESK-DIAL] the host said start; the dial rests at po=%.3f", static_cast<double>(sc.dlPoFilterOffset));
    return true;
}

void HostTurnTick() {
    std::string rest;
    if (!DC::SeenRestOf(StoppedPrefix(g_cycle), &rest)) return;
    float stopped = 0.f;
    CD::Scalars sc;
    if (!ParseFloat(rest, stopped) || !ReadDesk(sc)) return;
    uint32_t sent[static_cast<int>(coop::net::DeskInputField::Count)] = {};
    uint32_t received[static_cast<int>(coop::net::DeskInputField::Count)] = {};
    coop::desk_input_sync::dev::Counts(sent, received);
    const float diff = Fold(sc.dlPoFilterOffset - stopped);
    UE_LOGI("[DESK-DIAL] turn %d: the client's dial stopped at po=%.3f; the host's reads po=%.3f speed=%.3f (off by "
            "%.3f), stopped offsets received %u", g_cycle, static_cast<double>(stopped),
            static_cast<double>(sc.dlPoFilterOffset), static_cast<double>(sc.dlPoFilterSpeed),
            static_cast<double>(diff), received[static_cast<int>(coop::net::DeskInputField::PoFilterOffset)]);
    if (std::fabs(sc.dlPoFilterSpeed) > kRestEps) {
        HostEnd(Outcome::Fail, "the client's dial is at rest and the host's still turns (speed %.3f)",
                sc.dlPoFilterSpeed);
        return;
    }
    if (std::fabs(diff) > kOffsetEps) {
        HostEnd(Outcome::Fail, "the host's dial stopped %.3f degrees from where the client's did (client %.3f)", diff,
                stopped);
        return;
    }
    DC::Say(OkLine(g_cycle));
    if (++g_cycle == kCycles)
        HostEnd(Outcome::Pass, "%.0f turns each stopped where the client's did", static_cast<double>(kCycles));
}

void HostSameTick() {
    CD::Scalars sc;
    std::string rest;
    float v = 0.f;
    if (g_hph == HPh::BTurned) {
        if (!DC::SeenRestOf(kPrefixBTurned, &rest) || !ParseFloat(rest, v) || !ReadDesk(sc)) return;
        UE_LOGI("[DESK-DIAL] b turned against the holder: the host's dial reads speed=%.1f, b's own %.1f, the holder's "
                "%.1f", static_cast<double>(sc.dlPoFilterSpeed), static_cast<double>(v),
                static_cast<double>(kHolderSpeed));
        if (std::fabs(sc.dlPoFilterSpeed - kHolderSpeed) > kSpeedEps) {
            HostEnd(Outcome::Fail, "the second client's turn applied: the host's dial reads %.1f, the holder's is %.1f",
                    sc.dlPoFilterSpeed, kHolderSpeed);
            return;
        }
        if (std::fabs(v - kHolderSpeed) > kSpeedEps) {
            HostEnd(Outcome::Fail, "the second client's notches stayed on its desk: it reads %.1f, the holder's is %.1f",
                    v, kHolderSpeed);
            return;
        }
        DC::Say(kLineBOk);
        g_hph = HPh::AStopped;
    } else if (g_hph == HPh::AStopped) {
        if (!DC::SeenRestOf(kPrefixAStopped, &rest) || !ParseFloat(rest, v) || !ReadDesk(sc)) return;
        const float diff = Fold(sc.dlPoFilterOffset - v);
        UE_LOGI("[DESK-DIAL] a stopped at po=%.3f; the host's dial reads po=%.3f speed=%.3f (off by %.3f)",
                static_cast<double>(v), static_cast<double>(sc.dlPoFilterOffset), static_cast<double>(sc.dlPoFilterSpeed),
                static_cast<double>(diff));
        if (std::fabs(sc.dlPoFilterSpeed) > kRestEps) {
            HostEnd(Outcome::Fail, "the first client's dial is at rest and the host's still turns (speed %.3f)",
                    sc.dlPoFilterSpeed);
            return;
        }
        if (std::fabs(diff) > kOffsetEps) {
            HostEnd(Outcome::Fail, "the host's dial stopped %.3f degrees from where the first client's did (%.3f)", diff,
                    v);
            return;
        }
        g_hph = HPh::BSettled;
    } else if (g_hph == HPh::BSettled) {
        if (!DC::SeenRestOf(kPrefixBSettled, &rest) || !ParseFloat(rest, v)) return;
        UE_LOGI("[DESK-DIAL] b settled: its dial reads speed=%.3f", static_cast<double>(v));
        if (std::fabs(v) > kRestEps) {
            HostEnd(Outcome::Fail, "the second client's dial still turns after the holder's stop (speed %.3f)", v);
            return;
        }
        HostEnd(Outcome::Pass, "only the holder's turn applied, and every dial stopped at rest");
    }
}

// `left`: the first client left the dial at kHolderSpeed and the second turned it down to half; then the host leaves it
// one step faster and the second turns it back to rest.
void HostLeftTick() {
    static uint64_t s_turnAt = 0;
    if (g_hph == HPh::HostTurn) {   // the second client's hold has ended by then, or the host's own turn is refused
        if (NowMs() < s_turnAt) return;
        Notch(kStep);
        DC::Say(kLineHostTurned);
        g_hph = HPh::BTook2;
        return;
    }
    CD::Scalars sc;
    std::string rest;
    float v = 0.f;
    const char* const line = g_hph == HPh::BTook ? kPrefixBTook : g_hph == HPh::ASees ? kPrefixASees : kPrefixBTook2;
    if (!DC::SeenRestOf(line, &rest) || !ParseFloat(rest, v) || !ReadDesk(sc)) return;
    const float want = g_hph == HPh::BTook2 ? 0.f : kHolderSpeed * 0.5f;
    UE_LOGI("[DESK-DIAL] %s%.1f; the host's dial reads speed=%.1f, wanted %.1f", line, static_cast<double>(v),
            static_cast<double>(sc.dlPoFilterSpeed), static_cast<double>(want));
    if (std::fabs(sc.dlPoFilterSpeed - want) > kSpeedEps || std::fabs(v - want) > kSpeedEps) {
        HostEnd(Outcome::Fail, "a dial left turning could not be turned by another player: the host's reads %.1f, the "
                "client's %.1f", sc.dlPoFilterSpeed, v);
        return;
    }
    if (g_hph == HPh::BTook) {
        g_hph = HPh::ASees;
    } else if (g_hph == HPh::ASees) {
        s_turnAt = NowMs() + kLeftMs;
        g_hph = HPh::HostTurn;
    } else {
        HostEnd(Outcome::Pass, "a dial a client left turning, and one the host did, were each turned by another player");
    }
}

void HostTick(coop::net::Session& s) {
    if (g_over) return;
    CheckBound("host");
    if (g_hph == HPh::Setup) {
        if (!HostSetup(s)) return;
        g_hph = ArmOf() == Arm::Turn ? HPh::Cycle : ArmOf() == Arm::Same ? HPh::BTurned : HPh::BTook;
        return;
    }
    if (!DC::PollDue()) return;
    if (ArmOf() == Arm::Turn) HostTurnTick();
    else if (ArmOf() == Arm::Left) HostLeftTick();
    else HostSameTick();
}

// ---- the clients ------------------------------------------------------------------------------------------------

enum class CPh : uint8_t { WaitStart, Up, Hold, Down, Report, WaitOk, Settle, WaitAStopped, Done };
CPh      g_cph = CPh::WaitStart;
CPh      g_afterReport = CPh::Done;
std::string g_reportLine;
int      g_ccycle = 0;
uint64_t g_holdUntil = 0;
bool     g_nudged = false;

// This client's own dial, stopped: its offset is where the stop handed it over, read now. The line is said one tick
// later: the desk lane runs after the drills in a pump tick and sends the stop's speed and offset there, and the chat's
// pump sends the line at the start of the next, so the host has the offset delta before the line.
void RecordStopped(const char* prefix, CPh after) {
    CD::Scalars sc;
    if (!ReadDesk(sc)) return;
    char line[96];
    std::snprintf(line, sizeof line, "%s%.3f", prefix, static_cast<double>(sc.dlPoFilterOffset));
    g_reportLine = line;
    g_afterReport = after;
    g_cph = CPh::Report;
    UE_LOGI("[DESK-DIAL] this dial stopped at po=%.3f speed=%.3f", static_cast<double>(sc.dlPoFilterOffset),
            static_cast<double>(sc.dlPoFilterSpeed));
}

// Whether this client may start: its world is up and the desk resolves with the host's filters on (the host's toggle
// reaching this desk is the event) and its dial at rest.
bool ClientReady(CD::Scalars& sc, bool needFilters) {
    if (!coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
        return false;
    if (!ReadDesk(sc)) return false;
    if (!g_armedChat) {
        g_armedChat = true;
        DC::SeenHas(kLineStart);  // arms the chat history, so a line is kept whenever it was said
    }
    return !needFilters || (sc.dlActiveFrFilter && sc.dlActivePoFilter);
}

void ClientTurnTick() {
    CD::Scalars sc;
    switch (g_cph) {
    case CPh::WaitStart:
        if (!ClientReady(sc, true) || !DC::PollDue() || !DC::SeenHas(kLineStart)) return;
        if (std::fabs(sc.dlPoFilterSpeed) > kRestEps) {
            g_over = true;
            coop::rig_verdict::Say(Tag(), Outcome::Invalid, "this dial is not at rest at the start (speed %.3f)",
                                   static_cast<double>(sc.dlPoFilterSpeed));
            return;
        }
        g_turn.Begin(kStep);
        g_cph = CPh::Up;
        return;
    case CPh::Up:
        if (g_turn.Tick()) {
            g_holdUntil = NowMs() + kHoldMs;
            g_cph = CPh::Hold;
        }
        return;
    case CPh::Hold:
        if (NowMs() < g_holdUntil) return;
        g_turn.Begin(-kStep);
        g_cph = CPh::Down;
        return;
    case CPh::Down:
        if (!g_turn.Tick()) return;
        RecordStopped(StoppedPrefix(g_ccycle).c_str(), CPh::WaitOk);
        return;
    case CPh::Report:
        DC::Say(g_reportLine);
        g_cph = g_afterReport;
        return;
    case CPh::WaitOk:
        if (!DC::PollDue() || !DC::SeenHas(OkLine(g_ccycle))) return;
        if (++g_ccycle == kCycles) {
            g_cph = CPh::Done;
            return;
        }
        g_turn.Begin(kStep);
        g_cph = CPh::Up;
        return;
    default:
        return;
    }
}

// `same`: slot 1 is the holder (up, then back to rest), slot 2 turns against it.
void ClientSameTick(uint8_t slot) {
    CD::Scalars sc;
    if (slot == 1) {
        switch (g_cph) {
        case CPh::WaitStart:
            if (!ClientReady(sc, true) || !DC::PollDue() || !DC::SeenHas(kLineStart)) return;
            if (std::fabs(sc.dlPoFilterSpeed) > kRestEps) {
                g_over = true;
                coop::rig_verdict::Say(Tag(), Outcome::Invalid, "this dial is not at rest at the start (speed %.3f)",
                                       static_cast<double>(sc.dlPoFilterSpeed));
                return;
            }
            g_turn.Begin(kStep);
            g_cph = CPh::Up;
            return;
        case CPh::Up:
            if (!g_turn.Tick()) return;
            DC::Say(kLineAUp);
            g_cph = CPh::WaitOk;  // held until the second client has turned against it
            return;
        case CPh::WaitOk:
            if (NowMs() >= g_holdUntil) {   // a hold ends without notches: this hand keeps nudging the dial, and ends where it began
                g_holdUntil = NowMs() + kHoldMs;
                Notch(g_nudged ? -kNudge : kNudge);
                g_nudged = !g_nudged;
            }
            if (!DC::PollDue() || !DC::SeenHas(kLineBOk)) return;
            if (g_nudged) Notch(-kNudge);
            g_nudged = false;
            g_turn.Begin(-kStep);
            g_cph = CPh::Down;
            return;
        case CPh::Down:
            if (!g_turn.Tick()) return;
            RecordStopped(kPrefixAStopped, CPh::Done);
            return;
        case CPh::Report:
            DC::Say(g_reportLine);
            g_cph = g_afterReport;
            return;
        default:
            return;
        }
    }
    switch (g_cph) {
    case CPh::WaitStart:
        if (!ClientReady(sc, false) || !DC::PollDue() || !DC::SeenHas(kLineAUp)) return;
        g_turn.Begin(-kStep);
        g_cph = CPh::Down;
        return;
    case CPh::Down:
        if (!g_turn.Tick()) return;
        // The desk lane runs after the drills in a pump tick and puts a refused notch back there: read on the next.
        g_cph = CPh::Settle;
        return;
    case CPh::Settle: {
        if (!ReadDesk(sc)) return;
        char line[96];
        std::snprintf(line, sizeof line, "%s%.1f", kPrefixBTurned, static_cast<double>(sc.dlPoFilterSpeed));
        DC::Say(line);
        g_cph = CPh::WaitAStopped;
        return;
    }
    case CPh::WaitAStopped: {
        if (!DC::PollDue() || !DC::SeenHas(std::string(kPrefixAStopped)) || !ReadDesk(sc)) return;
        char line[96];
        std::snprintf(line, sizeof line, "%s%.1f", kPrefixBSettled, static_cast<double>(sc.dlPoFilterSpeed));
        DC::Say(line);
        g_cph = CPh::Done;
        return;
    }
    default:
        return;
    }
}

// `left`: slot 1 leaves the dial turning and says what it reads once slot 2 took it; slot 2 waits as a player who walks up
// does, turns it down to half, and later, when the host left it turning, back to rest.
void ClientLeftTick(uint8_t slot) {
    CD::Scalars sc;
    char line[96];
    if (slot == 1) {
        if (g_cph == CPh::WaitStart) {
            if (!ClientReady(sc, true) || !DC::PollDue() || !DC::SeenHas(kLineStart)) return;
            g_turn.Begin(kStep);
            g_cph = CPh::Up;
        } else if (g_cph == CPh::Up) {
            if (!g_turn.Tick()) return;
            DC::Say(kLineAUp);
            g_cph = CPh::WaitOk;
        } else if (g_cph == CPh::WaitOk) {
            if (!DC::PollDue() || !DC::SeenHas(std::string(kPrefixBTook)) || !ReadDesk(sc)) return;
            std::snprintf(line, sizeof line, "%s%.1f", kPrefixASees, static_cast<double>(sc.dlPoFilterSpeed));
            DC::Say(line);
            g_cph = CPh::Done;
        }
        return;
    }
    const bool second = g_ccycle == 1;
    switch (g_cph) {
    case CPh::WaitStart:
        if (!ClientReady(sc, false) || !DC::PollDue() || !DC::SeenHas(second ? kLineHostTurned : kLineAUp)) return;
        g_holdUntil = NowMs() + kLeftMs;
        g_cph = CPh::Hold;
        return;
    case CPh::Hold:
        if (NowMs() < g_holdUntil) return;
        g_turn.Begin(second ? -(kHolderSpeed * 0.5f + kStep) / kNotches : -kStep * 0.5f);
        g_cph = CPh::Down;
        return;
    case CPh::Down:
        if (!g_turn.Tick()) return;
        g_holdUntil = NowMs() + kHoldMs;   // the desk lane puts a refused notch back after the drills ran
        g_cph = CPh::Settle;
        return;
    case CPh::Settle:
        if (NowMs() < g_holdUntil || !ReadDesk(sc)) return;
        std::snprintf(line, sizeof line, "%s%.1f", second ? kPrefixBTook2 : kPrefixBTook, static_cast<double>(sc.dlPoFilterSpeed));
        DC::Say(line);
        g_cph = second ? CPh::Done : CPh::WaitStart;
        ++g_ccycle;
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (ArmOf() == Arm::Off || !session || !session->running() || !session->connected()) return;
    if (!g_armedMs) g_armedMs = NowMs();
    if (session->role() == coop::net::Role::Host) {
        HostTick(*session);
        return;
    }
    if (g_over || g_cph == CPh::Done) return;
    CheckBound("client");
    if (ArmOf() == Arm::Turn) {
        ClientTurnTick();
        return;
    }
    const uint8_t slot = coop::players::Registry::Get().LocalPeerId();
    if (slot != 1 && slot != 2) return;
    if (ArmOf() == Arm::Left) ClientLeftTick(slot);
    else ClientSameTick(slot);
}

void OnDisconnect() {
    g_armedMs = 0;
    g_over = false;
    g_turn = Turn{};
    g_hph = HPh::Setup;
    g_cycle = 0;
    g_filtersAsked = false;
    g_cph = CPh::WaitStart;
    g_afterReport = CPh::Done;
    g_reportLine.clear();
    g_ccycle = 0;
    g_holdUntil = 0;
    g_nudged = false;
    g_armedChat = false;
}

}  // namespace coop::dev::desk_dial_drill
