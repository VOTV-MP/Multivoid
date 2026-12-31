// coop/dev/console_drill_print.cpp -- the `print` part of console_drill: what a console prints for a line that only
// prints is read by everyone at it.
//
// Two typists at one console, slot 1 and then the host, each with a line no command names of its own, `debug help` and
// a command of the typist's own. Slot 2, whose terminal shows that console, reads once the answer to a last line,
// `time`, is there: it must hold the unknown line's answer and the help, and nothing of the typist's own command.

#include "coop/dev/sat_console_drill_holds.h"  // DrillPanels, EnterConsole, HoldsConsole
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "console_drill_detail.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/desk/sat_console.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::dev::console_drill::detail::print {
namespace {

namespace CD = coop::dev::sat_console_drill;
namespace DS = ue_wrap::device_screen;
namespace SC = ue_wrap::sat_console;

constexpr const wchar_t* kUnknown[] = {L"drill.nope0", L"drill.nope1"};  // by the typist's slot
constexpr const wchar_t* kOwnPrint = L"tracks cleared";
constexpr const wchar_t* kHelpPrint = L"debug metalog_out";
constexpr const wchar_t* kTimePrint = L"Current time";
constexpr size_t kLineCount = 4;
constexpr uint32_t kReadUnknown = 1, kReadHelp = 2, kReadOwn = 4;

int g_step = 0;        // HOST
size_t g_line = 0;     // the typist: the next of its lines

// The console typed at: the second of the drill's two, or the first where the second is the ROOT console, whose lines
// carry the alerts.
void* Console() {
    void* first = nullptr;
    void* second = nullptr;
    if (!CD::DrillPanels(first, second)) return nullptr;
    return second != SC::RootPanel() ? second : first;
}

// Type the typist's lines, one once the terminal is free of the one before. True when the last is typed.
bool TypeLines(int typist) {
    void* const term = SC::LocalTerminal();
    bool busy = false;
    if (!term || !SC::ReadProcessing(term, busy) || busy) return false;
    const wchar_t* const lines[kLineCount] = {L"rd.clearTrack", kUnknown[typist], L"debug help", L"time"};
    SC::RunCommand(term, lines[g_line]);
    UE_LOGI("[CONSOLE-DRILL] typed '%ls'", lines[g_line]);
    if (++g_line < kLineCount) return false;
    g_line = 0;
    return true;
}

// HOST: slot 2's reading of one typist's lines. False when it has not come, or ended the run.
bool Read(Check check, const char* typist) {
    uint32_t mask = 0;
    if (!Take(Word::PrintMask, 2, mask)) return false;
    return Judge(check, mask == (kReadUnknown | kReadHelp),
                 "slot 2 reads %s's lines at the console: the unknown line's answer %d, the help %d, the typist's own %d",
                 typist, (mask & kReadUnknown) ? 1 : 0, (mask & kReadHelp) ? 1 : 0, (mask & kReadOwn) ? 1 : 0) &&
           Close(check);
}

}  // namespace

void Host(coop::net::Session& s) {
    void* const console = Console();
    void* const me = coop::players::Registry::Get().Local();
    if (!console || !me) return;
    uint32_t v = 0;
    switch (g_step) {
    case 0:
        SayTo(s, 2, Word::PrintWatch);
        Enter("slot 2's word that its terminal shows the console");
        g_step = 1;
        break;
    case 1:
        if (!Take(Word::PrintWatching, 2, v)) return;
        SayTo(s, 2, Word::PrintRead, 1);
        SayTo(s, 1, Word::PrintType);
        Enter("slot 2's reading of slot 1's lines");
        g_step = 2;
        break;
    case 2:
        if (!Read(Check::PrintGuest, "slot 1")) return;
        SayTo(s, 1, Word::PrintLeave);
        Enter("slot 1's leaving of the console");
        g_step = 3;
        break;
    case 3:
        if (CD::HoldsConsole(console, 1)) return;
        if (!CD::EnterConsole(console)) return Invalid("the host could not enter the console");
        Enter("the host's hold of the console");
        g_step = 4;
        break;
    case 4:
        if (!CD::HoldsConsole(console, 0)) return;
        SayTo(s, 2, Word::PrintRead, 0);
        Enter("slot 2's reading of the host's lines");
        g_step = 5;
        break;
    case 5:
        if (TypeLines(0)) g_step = 6;
        break;
    case 6:
        if (!Read(Check::PrintHost, "the host")) return;
        DS::ForceExitInterface(me);
        NextPart();
        break;
    }
}

bool Guest(coop::net::Session& s, Word word, uint32_t value, int& step) {
    void* const console = Console();
    void* const me = coop::players::Registry::Get().Local();
    void* const term = SC::LocalTerminal();
    if (!console || !me || !term) return false;
    switch (word) {
    case Word::PrintWatch:
        if (!SC::WriteUsed(term, console)) return false;
        Say(s, Word::PrintWatching);
        return true;
    case Word::PrintType:
        if (step == 0) {
            if (!CD::EnterConsole(console)) {
                Stuck(s, "it could not enter the console");
                return false;
            }
            step = 1;
        }
        return CD::HoldsConsole(console, 1) && TypeLines(1);
    case Word::PrintRead: {
        std::wstring log;
        if (!SC::ReadLog(term, log)) return false;
        // The time answers last. With the typist's line on this terminal, only a time behind it counts.
        const size_t echo = log.find(kUnknown[value ? 1 : 0]);
        if (log.find(kTimePrint, echo == std::wstring::npos ? 0 : echo) == std::wstring::npos) return false;
        uint32_t mask = 0;
        if (echo != std::wstring::npos) {
            if (log.find(L"err", echo) != std::wstring::npos) mask |= kReadUnknown;
            if (log.find(kHelpPrint, echo) != std::wstring::npos) mask |= kReadHelp;
        }
        if (log.find(kOwnPrint) != std::wstring::npos) mask |= kReadOwn;
        SC::WriteLog(term, L"");   // the next typist's lines are read on their own
        Say(s, Word::PrintMask, mask);
        return true;
    }
    case Word::PrintLeave:
        DS::ForceExitInterface(me);
        return true;
    default:
        return true;
    }
}

void Reset() {
    g_step = 0;
    g_line = 0;
}

}  // namespace coop::dev::console_drill::detail::print
