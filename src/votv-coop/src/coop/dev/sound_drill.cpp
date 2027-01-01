// coop/dev/sound_drill.cpp -- see coop/dev/sound_drill.h.

#include "coop/dev/sound_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/sound_catalog.h"
#include "coop/world/sound_relay.h"
#include "harness/autotest/peer_signal.h"
#include "sound_drill_detail.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cctype>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

namespace coop::dev::sound_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace PS = harness::autotest::peer_signal;
namespace SC = coop::sound_catalog;
namespace SR = coop::sound_relay;
using detail::Arm;
using detail::kHead;

constexpr const char* kTag = "sound";
constexpr uint64_t kBoundMs = 120000;   // INVALID bound of a wait: an event that did not come
constexpr uint64_t kArriveMs = 300000;  // the same for the other peers' arrival: client 2 loads a world after client 1 is in

// The row's words, in the order of Arm.
constexpr const char* kPartNames[] = {"hit", "knock", "far", "hostworld", "index", "grime", "tool", "near", "body", "device",
                                      "repair", "grill"};

// The parts of this launch, in the order the row writes them; none: the drill is off.
const std::vector<Arm>& Parts() {
    static const std::vector<Arm> s = [] {
        std::vector<Arm> parts;
        std::string word;
        for (const char c : coop::config::ResolveString(coop::config_registry::rows::sound_drill) + ",") {
            if (c != ',') {
                if (!std::isspace(static_cast<unsigned char>(c)))
                    word += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                continue;
            }
            for (size_t i = 0; i < std::size(kPartNames); ++i)
                if (word == kPartNames[i]) parts.push_back(static_cast<Arm>(i));
            word.clear();
        }
        return parts;
    }();
    return s;
}

// A run of several reds: the host's table is without the tools', the body's or the devices' sounds, and the question is
// whether every part goes red.
bool RedRun() { return SC::DevRed().callersOff != 0; }

// Where a part stands on this peer. The host marks `part_<n>` (Open), waits each client's `in_<n>_<slot>` (Await), takes
// its base and marks `go_<n>`; a client waits `part_<n>` (Open), starts over, takes its base, marks in, and waits the go
// (Await). No actor acts before the go (Act). Over: a client's last part has ended, and it waits for the host's verdict.
enum class Step : uint8_t { Open, Await, Act, Over };

bool g_begun = false;
bool g_ended = false;   // the run
bool g_go = false;      // every peer is in: the parts run
size_t g_at = 0;        // the part's place in the list; its number is one more
Step g_step = Step::Open;
SR::Counts g_base;      // the relay's counts as the part began here
const char* g_phase = "the arrival of the other peers";
uint64_t g_phaseAt = 0;

uint64_t Now() { return ::GetTickCount64(); }
int MySlot() { return static_cast<int>(coop::players::Registry::Get().LocalPeerId()); }
bool IsHost() { return coop::roster::LocalIsHost(); }
const char* Who() { return IsHost() ? "the host" : (MySlot() == 1 ? "client 1" : "client 2"); }

const char* WordOf(RV::Outcome o) {
    return o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
}

// The host's verdict, the one of the run, told to the others, who end without one.
void End(RV::Outcome o, const char* fmt, ...) {
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    g_ended = true;
    PS::Mark("end", std::string(1, WordOf(o)[0]) + " " + text);
    RV::Say(kTag, o, "%s", text);
}

// The red a part stands for in a run of reds, as the row sound_table_red writes it.
const char* RedName(Arm arm) {
    const bool device = arm == Arm::Device || arm == Arm::Repair || arm == Arm::Grill;
    return arm == Arm::Tool ? "tools" : device ? "devices" : detail::PartName(arm);
}

// The run's parts, comma-joined; in a run of reds, the reds they stand for.
std::string Names() {
    std::string names;
    for (const Arm arm : Parts()) {
        if (!names.empty()) names += ", ";
        names += RedRun() ? RedName(arm) : detail::PartName(arm);
    }
    return names;
}

void NextPart(Step step) {
    ++g_at;
    g_step = step;
    detail::Enter("the host's next part");
}

// The host: what the part that ended means for the run.
void Conclude(RV::Outcome o, const char* why) {
    const Arm arm = Parts()[g_at];
    const bool last = g_at + 1 == Parts().size();
    if (RedRun()) {
        if (o != RV::Outcome::Fail) End(RV::Outcome::Invalid, "the red '%s' was not seen: %s", RedName(arm), why);
        else if (last) End(RV::Outcome::Fail, "every red was seen (%s); the last: %s", Names().c_str(), why);
        else NextPart(Step::Open);
        return;
    }
    if (o != RV::Outcome::Pass) End(o, "part '%s': %s", detail::PartName(arm), why);
    else if (last) End(RV::Outcome::Pass, "every part passed (%s); the last: %s", Names().c_str(), why);
    else NextPart(Step::Open);
}

// A client: the part has ended, so it waits for the next one, or for the host's verdict.
void Leave() { NextPart(g_at + 1 < Parts().size() ? Step::Open : Step::Over); }

bool RunOver() {
    if (g_ended) return true;
    std::string text;
    if (PS::Peek("end", text) && !text.empty()) {
        g_ended = true;
        UE_LOGI("%sthe run was ended by the host: %s", kHead, text.c_str());
    }
    return g_ended;
}

// Another peer ended this part: the host takes what it found, a client goes on.
bool PartEnded() {
    std::string text;
    if (!PS::Peek(detail::PartMark("end").c_str(), text) || text.size() < 2) return false;
    if (!IsHost()) {
        UE_LOGI("%spart %s was ended by another peer: %s", kHead, detail::PartName(Parts()[g_at]), text.c_str());
        Leave();
        return true;
    }
    const RV::Outcome o = text[0] == 'P' ? RV::Outcome::Pass : text[0] == 'F' ? RV::Outcome::Fail : RV::Outcome::Invalid;
    UE_LOGI("%spart %s: %s %s", kHead, detail::PartName(Parts()[g_at]), WordOf(o), text.c_str() + 2);
    Conclude(o, text.c_str() + 2);
    return true;
}

bool Overdue() {
    const uint64_t bound = g_go ? kBoundMs : kArriveMs;
    if (Now() - g_phaseAt <= bound) return false;
    detail::Decide(RV::Outcome::Invalid, "%s: no event within %llu s on %s", g_phase,
                   static_cast<unsigned long long>(bound / 1000), Who());
    return true;
}

bool WorldUp(coop::net::Session& s) {
    if (!coop::players::Registry::Get().Local()) return false;
    if (IsHost()) return s.IsSlotWorldReady(1) && (detail::Clients() < 2 || s.IsSlotWorldReady(2));
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

bool HostHasBodyOfClient1() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
    return rp && rp->valid() && rp->HasPose();
}

// True once every peer is in and the host has said go. The clients mark themselves in on every tick until the host's
// go is read: a peer whose drill began later reads only a mark written after its own start.
bool Arrive(coop::net::Session& s) {
    if (!g_begun) {
        if (!WorldUp(s)) return false;
        if (!PS::Begin(kTag)) {   // says its own INVALID line
            g_ended = true;
            return false;
        }
        g_begun = true;
        detail::Enter("the arrival of the other peers");
        UE_LOGI("%sarmed on %s (slot %d), parts %s", kHead, Who(), MySlot(), Names().c_str());
    }
    if (RunOver()) return false;
    if (g_go) return true;
    if (Overdue()) return false;
    if (IsHost()) {
        std::string text;
        for (int slot = 1; slot <= detail::Clients(); ++slot)
            if (!PS::Peek(("up_" + std::to_string(slot)).c_str(), text)) return false;
        if (!HostHasBodyOfClient1()) return false;
        PS::Mark("go");
    } else {
        PS::Mark(("up_" + std::to_string(MySlot())).c_str(), "up");
        std::string text;
        if (!PS::Peek("go", text)) return false;
    }
    g_go = true;
    detail::Enter("the host's next part");
    UE_LOGI("%severy peer is in: go", kHead);
    return true;
}

// This peer's part begins: its own work starts over, and the counts from here are the part's.
void BeginPart() {
    detail::BeginActs();
    g_base = SR::GetCounts();
}

void OpenPart() {
    std::string text;
    if (IsHost()) {
        PS::Mark(detail::PartMark("part").c_str());
        detail::Enter("the clients' word that the part began");
    } else {
        if (!PS::Peek(detail::PartMark("part").c_str(), text)) return;
        BeginPart();
        PS::Mark(detail::PartMark("in", MySlot()).c_str());
        detail::Enter("the host's go of the part");
    }
    g_step = Step::Await;
}

void AwaitPart() {
    std::string text;
    if (IsHost()) {
        for (int slot = 1; slot <= detail::Clients(); ++slot)
            if (!PS::Peek(detail::PartMark("in", slot).c_str(), text)) return;
        BeginPart();
        PS::Mark(detail::PartMark("go").c_str());
    } else if (!PS::Peek(detail::PartMark("go").c_str(), text)) {
        return;
    }
    g_step = Step::Act;
    detail::Enter("the part's own event");
    UE_LOGI("%spart %s begins", kHead, detail::PartName(Parts()[g_at]));
}

}  // namespace

namespace detail {

const char* PartName(Arm arm) { return kPartNames[static_cast<size_t>(arm)]; }

void Decide(RV::Outcome o, const char* fmt, ...) {
    if (g_ended) return;
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    UE_LOGI("%spart %s: %s %s", kHead, PartName(Parts()[g_at]), WordOf(o), text);
    PS::Mark(PartMark("end").c_str(), std::string(1, WordOf(o)[0]) + " " + text);
    if (IsHost()) Conclude(o, text);
    else if (g_go) Leave();
    else g_ended = true;   // no part ran here: the host reads this as its first part's end
}

void Enter(const char* phase) {
    g_phase = phase;
    g_phaseAt = Now();
}

SR::Counts PartCounts() {
    SR::Counts c = SR::GetCounts();
    c.playedHere -= g_base.playedHere;
    c.sent -= g_base.sent;
    c.notCatalogued -= g_base.notCatalogued;
    c.notReadyHere -= g_base.notReadyHere;
    c.played -= g_base.played;
    c.playedSparks -= g_base.playedSparks;
    c.playedNear -= g_base.playedNear;
    c.actsPlaced -= g_base.actsPlaced;
    c.watchedInEar -= g_base.watchedInEar;
    for (int i = 0; i < static_cast<int>(SR::Refusal::kCount); ++i) c.refused[i] -= g_base.refused[i];
    return c;
}

std::string PartMark(const char* name) { return std::string(name) + "_" + std::to_string(g_at + 1); }
std::string PartMark(const char* name, int slot) { return PartMark(name) + "_" + std::to_string(slot); }

int Clients() {
    const bool nearAlone = Parts().size() == 1 && Parts()[0] == Arm::Near;
    return nearAlone || RedRun() || SC::DevRed().nearOff ? 1 : 2;
}

}  // namespace detail

void Tick(coop::net::Session* session) {
    if (Parts().empty() || g_ended || !session || !session->running() || !session->connected()) return;
    if (!Arrive(*session)) return;
    if (g_step == Step::Over) return;
    if (PartEnded() || Overdue()) return;
    switch (g_step) {
    case Step::Open: OpenPart(); break;
    case Step::Await: AwaitPart(); break;
    case Step::Act: detail::Act(*session, Parts()[g_at], IsHost(), MySlot()); break;
    case Step::Over: break;
    }
}

}  // namespace coop::dev::sound_drill
