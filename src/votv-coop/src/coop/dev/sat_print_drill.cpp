// coop/dev/sat_print_drill.cpp -- see coop/dev/sat_print_drill.h. Each step ends on a state this peer reads or a word another
// said; the bound only says INVALID.

#include "coop/dev/sat_print_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/sat_console_drill_holds.h"  // DrillPanels, EnterConsole, HoldsConsole
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/sat_console.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>

namespace coop::dev::sat_print_drill {
namespace {

namespace CD = coop::dev::sat_console_drill;
namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;
namespace SC = ue_wrap::sat_console;
using Clock = std::chrono::steady_clock;

// The typist's own first, then the two that only print, then the one the host runs whatever the change.
constexpr const wchar_t* kLines[] = {L"rd.clearTrack", L"drill.nope", L"debug help", L"time"};
constexpr const wchar_t* kOwnPrint = L"tracks cleared";
constexpr const wchar_t* kHelpPrint = L"debug metalog_out";
constexpr const wchar_t* kTimePrint = L"Current time";
constexpr const char* kReady = "[SAT-PRINT] slot 2 watches;";
constexpr const char* kReads = "[SAT-PRINT] slot 2 reads ";
constexpr auto kBound = std::chrono::seconds(180);

enum class Step : uint8_t { Ready, Enter, Type, Over };

Step              g_step = Step::Ready;
size_t            g_line = 0;     // the typist: the next of kLines
bool              g_over = false;   // the host: the verdict was said
Clock::time_point g_since{};      // the host: slot 2 was in the world

const std::string& Mode() {
    static const std::string s_mode = coop::config::ResolveString(coop::config_registry::rows::sat_print_drill);
    return s_mode;
}

uint8_t TypistSlot() { return Mode() == "host" ? 0 : 1; }

// The console typed at: the first of the drill's two for the host, the second for the client.
void* Console() {
    void* first = nullptr;
    void* second = nullptr;
    if (!CD::DrillPanels(first, second)) return nullptr;
    return TypistSlot() == 0 ? first : second;
}

void End(RV::Outcome how, const char* why) {
    RV::Say("sat_print", how, "%s", why);
    g_over = true;
}

// The typist: enters the console, and types each line once the terminal is free of the one before.
void TypistTick() {
    if (g_step == Step::Over || !DC::SeenHas(kReady)) return;
    void* const panel = Console();
    void* const term = SC::LocalTerminal();
    if (!panel || !term) return;
    if (g_step == Step::Ready) {
        if (CD::EnterConsole(panel)) g_step = Step::Enter;
        return;
    }
    CD::TickEnterTail();
    if (g_step == Step::Enter) {
        if (CD::HoldsConsole(panel, TypistSlot())) g_step = Step::Type;
        return;
    }
    bool busy = false;
    if (!SC::ReadProcessing(term, busy) || busy) return;
    SC::RunCommand(term, kLines[g_line]);
    UE_LOGI("[SAT-PRINT] typed '%ls'", kLines[g_line]);
    if (++g_line == std::size(kLines)) g_step = Step::Over;
}

// Slot 2: its terminal is turned to the console, and read when the time is there.
void WatcherTick() {
    if (g_step == Step::Over) return;
    void* const panel = Console();
    void* const term = SC::LocalTerminal();
    if (!panel || !term) return;
    if (g_step == Step::Ready) {
        if (!SC::WriteUsed(term, panel)) return;
        DC::Say(kReady);
        g_step = Step::Type;
        return;
    }
    std::wstring log;
    if (!SC::ReadLog(term, log) || log.find(kTimePrint) == std::wstring::npos) return;
    const size_t echo = log.find(kLines[1]);
    const bool nope = echo != std::wstring::npos && log.find(L"err", echo) != std::wstring::npos;
    const bool help = log.find(kHelpPrint) != std::wstring::npos;
    const bool own = log.find(kOwnPrint) != std::wstring::npos;
    DC::Say(std::string(kReads) + (nope ? "unknown " : "") + (help ? "help " : "") + (own ? "own " : "") + "time;");
    g_step = Step::Over;
}

void HostJudge(coop::net::Session& s) {
    if (!s.IsSlotWorldReady(1) || !s.IsSlotWorldReady(2)) return;
    if (g_since == Clock::time_point{}) g_since = Clock::now();
    std::string reads;
    if (!DC::SeenRestOf(kReads, &reads)) {
        if (Clock::now() - g_since > kBound) End(RV::Outcome::Invalid, "slot 2 never read the time on the typist's console");
        return;
    }
    const std::string why = "slot 2 reads on the typist's console: " + reads;
    End(reads == "unknown help time;" ? RV::Outcome::Pass : RV::Outcome::Fail, why.c_str());
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (Mode().empty() || !session || !session->connected() || g_over) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (!host && !coop::net_pump::HasAnnouncedWorldReady()) return;
    DC::SeenHas(kReady);  // starts the record of what is said
    const uint8_t slot = host ? 0 : static_cast<uint8_t>(coop::players::Registry::Get().LocalPeerId());
    if (slot == TypistSlot()) TypistTick();
    if (slot == 2) WatcherTick();
    if (host) HostJudge(*session);
}

void OnDisconnect() {
    g_step = Step::Ready;
    g_line = 0;
    g_over = false;
    g_since = {};
}

}  // namespace coop::dev::sat_print_drill
