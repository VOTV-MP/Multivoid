// coop/dev/console_drill.cpp -- see coop/dev/console_drill.h. The list of parts, their order, the red arms and the one
// verdict; each part's own steps are in console_drill_box.cpp, _print.cpp and _alert.cpp.

#include "coop/dev/console_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_waits.h"
#include "coop/dev/sat_console_drill_holds.h"  // TickEnterTail: a console entered as the game's panel enters it
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "console_drill_detail.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <iterator>
#include <string>
#include <vector>

namespace coop::dev::console_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
using detail::Check;
using detail::Word;

constexpr const char* kTag = "console";

enum class Part : uint8_t { Box, Print, Alert };
constexpr const char* kPartNames[] = {"box", "print", "alert"};
constexpr const char* kRedNames[] = {"sat_box_off", "sat_print_off", "alert_terminal_off", "server_alert_cue_off",
                                     "server_alert_ring_off", "console_view_off",
                                     "sat_mute_off"};
// The red arms each check can show, in the order of Check.
constexpr uint32_t kShows[static_cast<int>(Check::Count)] = {
    detail::kRedBox, detail::kRedPrint, detail::kRedMute | detail::kRedPrint, detail::kRedView, detail::kRedPrint,
    detail::kRedAlert, detail::kRedCue | detail::kRedRing};

struct Msg {
    Word word;
    uint8_t slot;
    uint32_t value;
};

struct Run {
    bool started = false, ended = false;
    uint32_t read = 0;            // the next marker this peer takes
    uint32_t scanned = 0;         // GUEST: the markers already looked at for the run's end
    // HOST
    std::vector<Msg> inbox;
    bool armedKnown = false;
    uint32_t armed = 0, seen = 0;
    size_t at = 0;                // the part's place in the list
    const char* step = "";
    uint64_t deadline = 0;
    // GUEST
    bool redsSent = false, stuck = false;
    int sub = 0;                  // the step counter of the word it is on
    uint32_t word = 0;            // that word
};
Run g_run;
coop::dev::DrillWaits g_waits{"CONSOLE-DRILL"};
coop::net::Session* g_session = nullptr;

// The parts of this launch, in the order the row writes them; none: the drill is off.
const std::vector<Part>& Parts() {
    static const std::vector<Part> s = [] {
        std::vector<Part> parts;
        bool listed[std::size(kPartNames)] = {};
        std::string word;
        for (const char c : coop::config::ResolveString(coop::config_registry::rows::console_drill) + ",") {
            if (c != ',') {
                if (!std::isspace(static_cast<unsigned char>(c)))
                    word += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                continue;
            }
            for (size_t i = 0; i < std::size(kPartNames); ++i)
                if (word == kPartNames[i] && !listed[i]) {
                    listed[i] = true;
                    parts.push_back(static_cast<Part>(i));
                }
            word.clear();
        }
        return parts;
    }();
    return s;
}

// The checks of the listed parts, in the order they are reached.
std::vector<Check> Checks() {
    std::vector<Check> checks;
    for (const Part part : Parts()) {
        if (part == Part::Box) checks.push_back(Check::Box);
        if (part == Part::Print) checks.insert(checks.end(), {Check::PrintGuest, Check::Mute, Check::View, Check::PrintHost});
        if (part == Part::Alert) checks.insert(checks.end(), {Check::AlertLine, Check::Siren});
    }
    return checks;
}

uint32_t LocalReds() {
    uint32_t reds = 0;
    if (coop::config::ResolveFlag(coop::config_registry::rows::sat_box_off)) reds |= detail::kRedBox;
    if (coop::config::ResolveFlag(coop::config_registry::rows::sat_print_off)) reds |= detail::kRedPrint;
    if (coop::config::ResolveFlag(coop::config_registry::rows::alert_terminal_off)) reds |= detail::kRedAlert;
    if (coop::config::ResolveFlag(coop::config_registry::rows::server_alert_cue_off)) reds |= detail::kRedCue;
    if (coop::config::ResolveFlag(coop::config_registry::rows::server_alert_ring_off)) reds |= detail::kRedRing;
    if (coop::config::ResolveFlag(coop::config_registry::rows::console_view_off)) reds |= detail::kRedView;
    if (coop::config::ResolveFlag(coop::config_registry::rows::sat_mute_off)) reds |= detail::kRedMute;
    return reds;
}

std::string RedNames(uint32_t reds) {
    std::string names;
    for (size_t i = 0; i < std::size(kRedNames); ++i)
        if (reds & (1u << i)) names += (names.empty() ? "" : ", ") + std::string(kRedNames[i]);
    return names;
}

std::string PartList() {
    std::string names;
    for (const Part part : Parts())
        names += (names.empty() ? "" : ", ") + std::string(kPartNames[static_cast<size_t>(part)]);
    return names;
}

int MySlot() { return static_cast<int>(coop::players::Registry::Get().LocalPeerId()); }
bool IsHost() { return g_session->role() == coop::net::Role::Host; }

uint32_t Token(Word word, uint32_t value) {
    const uint32_t slot = IsHost() ? 0u : static_cast<uint32_t>(MySlot());
    return (static_cast<uint32_t>(word) << 24) | ((slot & 0xFFu) << 16) | (value & 0xFFFFu);
}

// HOST: the verdict, the one of the run, and the word that ends the guests.
void End(RV::Outcome o, const char* fmt, ...) {
    if (g_run.ended) return;
    char text[400] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    detail::print::Release();
    RV::Say(kTag, o, "%s", text);
    detail::Say(*g_session, Word::Ended);
    g_run.ended = true;
}

// HOST: the two guests' first words, with the reds armed on them. False until they are in.
bool KnowReds(coop::net::Session& s) {
    if (g_run.armedKnown) return true;
    if (!g_run.deadline) {
        if (!s.IsSlotWorldReady(1) || !s.IsSlotWorldReady(2)) {
            g_waits.For("both guests' worlds to be ready");
            return false;
        }
        detail::Enter("the two guests' first words");
    }
    if (!detail::Have(Word::Reds, 1) || !detail::Have(Word::Reds, 2)) return false;
    uint32_t one = 0, two = 0;
    detail::Take(Word::Reds, 1, one);
    detail::Take(Word::Reds, 2, two);
    g_run.armedKnown = true;
    g_run.armed = LocalReds() | one | two;
    UE_LOGI("[CONSOLE-DRILL] parts %s, red arms: %s", PartList().c_str(),
            g_run.armed ? RedNames(g_run.armed).c_str() : "none");
    uint32_t shown = 0;
    for (const Check check : Checks()) shown |= kShows[static_cast<int>(check)];
    if (g_run.armed & ~shown) {
        End(RV::Outcome::Invalid, "the red '%s' was not seen: no listed part can show it",
            RedNames(g_run.armed & ~shown).c_str());
        return false;
    }
    if ((g_run.armed & detail::kRedMute) && (g_run.armed & detail::kRedPrint)) {
        // With the lines that only print kept where they were typed, the muted line no command names never comes to
        // the gate.
        End(RV::Outcome::Invalid, "the reds 'sat_print_off' and 'sat_mute_off' cannot be shown in one run");
        return false;
    }
    detail::Enter("the first part's event");
    return true;
}

void HostTick(coop::net::Session& s) {
    while (g_run.read < DM::Count(DM::Tag::kConsole)) {
        const uint32_t t = DM::TokenAt(DM::Tag::kConsole, g_run.read++);
        g_run.inbox.push_back({static_cast<Word>(t >> 24), static_cast<uint8_t>((t >> 16) & 0xFFu), t & 0xFFFFu});
    }
    for (uint8_t slot = 1; slot <= 2; ++slot) {
        uint32_t on = 0;
        if (detail::Take(Word::Stuck, slot, on))
            return End(RV::Outcome::Invalid, "slot %u could not go on at its word %u", slot, on);
    }
    if (g_run.deadline && ::GetTickCount64() > g_run.deadline)
        return End(RV::Outcome::Invalid, "no event in time: %s", g_run.step);
    if (*g_run.step) g_waits.For(g_run.step);
    if (!KnowReds(s) || g_run.at >= Parts().size()) return;
    switch (Parts()[g_run.at]) {
    case Part::Box: detail::box::Host(s); break;
    case Part::Print: detail::print::Host(s); break;
    case Part::Alert: detail::alert::Host(s); break;
    }
}

// One of the host's words: true once it is done. A word of no part is passed over.
bool Do(coop::net::Session& s, Word word, uint32_t value) {
    switch (word) {
    case Word::BoxWalk: return detail::box::Guest(s, word, value, g_run.sub);
    case Word::PrintWatch:
    case Word::PrintType:
    case Word::PrintRead:
    case Word::PrintLeave:
    case Word::PrintView:
    case Word::PrintMutedType:
    case Word::PrintMutedRead: return detail::print::Guest(s, word, value, g_run.sub);
    case Word::AlertBegin:
    case Word::AlertBroken: return detail::alert::Guest(s, word, value, g_run.sub);
    default: return true;
    }
}

// A guest does the host's words one at a time, in their order; the run's end wins over the word it is on.
void GuestTick(coop::net::Session& s) {
    const uint32_t count = DM::Count(DM::Tag::kConsole);
    for (; g_run.scanned < count; ++g_run.scanned) {
        if (static_cast<Word>(DM::TokenAt(DM::Tag::kConsole, g_run.scanned) >> 24) != Word::Ended) continue;
        g_run.ended = true;
        detail::box::Reset();   // a walk still going is let go
        return;
    }
    if (g_run.stuck) return;
    if (!coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle ||
        !coop::players::Registry::Get().Local()) {
        g_waits.For("this guest's body and world");
        return;
    }
    if (!g_run.redsSent) {
        g_run.redsSent = true;
        detail::Say(s, Word::Reds, LocalReds());
    }
    if (g_run.read >= count) {
        g_waits.For("the host's next word");
        return;
    }
    const uint32_t t = DM::TokenAt(DM::Tag::kConsole, g_run.read);
    g_run.word = t >> 24;
    if (!Do(s, static_cast<Word>(g_run.word), t & 0xFFFFu)) {
        if (!g_run.stuck && g_waits.For("the end of the host's word"))
            UE_LOGI("[CONSOLE-DRILL] at word %u (value %u), its step %d", g_run.word, t & 0xFFFFu, g_run.sub);
        return;
    }
    g_waits.Over();
    g_run.sub = 0;
    ++g_run.read;
}

}  // namespace

namespace detail {

void Say(coop::net::Session& s, Word word, uint32_t value) { DM::Send(s, DM::Tag::kConsole, Token(word, value)); }

void SayTo(coop::net::Session& s, int slot, Word word, uint32_t value) {
    DM::SendToSlot(s, slot, DM::Tag::kConsole, Token(word, value));
}

bool Have(Word word, uint8_t slot) {
    for (const Msg& m : g_run.inbox)
        if (m.word == word && m.slot == slot) return true;
    return false;
}

bool Take(Word word, uint8_t slot, uint32_t& value) {
    for (auto it = g_run.inbox.begin(); it != g_run.inbox.end(); ++it) {
        if (it->word != word || it->slot != slot) continue;
        value = it->value;
        g_run.inbox.erase(it);
        return true;
    }
    return false;
}

bool Armed(uint32_t red) { return (g_run.armed & red) != 0; }

void Enter(const char* step, uint64_t boundMs) {
    g_run.step = step;
    g_run.deadline = ::GetTickCount64() + boundMs;
}

bool Judge(Check check, bool ok, const char* fmt, ...) {
    if (g_run.ended) return false;
    char text[320] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    UE_LOGI("[CONSOLE-DRILL] %s: %s", ok ? "as it must be" : "not as it must be", text);
    if (ok) return true;
    const uint32_t shown = kShows[static_cast<int>(check)] & g_run.armed;
    if (!shown) {
        End(RV::Outcome::Fail, "%s", text);
        return false;
    }
    g_run.seen |= shown;
    if (g_run.seen != g_run.armed) return true;
    End(RV::Outcome::Fail, "every red was seen (%s); the last: %s", RedNames(g_run.armed).c_str(), text);
    return false;
}

bool Close(Check check) {
    if (g_run.ended) return false;
    uint32_t later = 0;
    bool past = false;
    for (const Check c : Checks()) {
        if (past) later |= kShows[static_cast<int>(c)];
        if (c == check) past = true;
    }
    const uint32_t unseen = g_run.armed & ~g_run.seen & ~later;
    if (!unseen) return true;
    End(RV::Outcome::Invalid, "the red '%s' was not seen: every check that can show it has passed", RedNames(unseen).c_str());
    return false;
}

void Invalid(const char* fmt, ...) {
    char text[320] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    End(RV::Outcome::Invalid, "%s", text);
}

void NextPart() {
    if (g_run.ended) return;
    if (++g_run.at < Parts().size()) return Enter("the next part's event");
    // Close has ended a red run by now; an armed run that reaches here proves nothing.
    if (g_run.armed) return End(RV::Outcome::Invalid, "the red '%s' was not seen", RedNames(g_run.armed & ~g_run.seen).c_str());
    End(RV::Outcome::Pass, "every part passed (%s)", PartList().c_str());
}

void Stuck(coop::net::Session& s, const char* why) {
    UE_LOGW("[CONSOLE-DRILL] this guest cannot go on at word %u: %s", g_run.word, why);
    Say(s, Word::Stuck, g_run.word);
    g_run.stuck = true;
}

}  // namespace detail

void Tick(coop::net::Session* session) {
    if (Parts().empty() || g_run.ended || !session || !session->connected()) return;
    g_session = session;
    coop::dev::sat_console_drill::TickEnterTail();
    if (!g_run.started) {
        g_run.started = true;
        DM::Enable();
        g_run.read = g_run.scanned = DM::Count(DM::Tag::kConsole);
    }
    if (IsHost()) HostTick(*session);
    else if (MySlot() == 1 || MySlot() == 2) GuestTick(*session);
}

void OnDisconnect() {
    if (Parts().empty()) return;
    detail::box::Reset();
    detail::print::Reset();
    detail::alert::Reset();
    g_run = Run{};
    g_session = nullptr;
}

}  // namespace coop::dev::console_drill
