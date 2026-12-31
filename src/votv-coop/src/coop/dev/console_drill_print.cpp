// coop/dev/console_drill_print.cpp -- the `print` part of console_drill: what a console prints for a line that only
// prints is read by everyone at it.
//
// Two typists at one console, slot 1 and then the host, each with a line no command names of its own, `debug help` and
// a command of the typist's own. Slot 2, whose terminal shows that console, reads once the answer to a last line,
// `time`, is there: it must hold the unknown line's answer and the help, and nothing of the typist's own command.
// Between the two, slot 1 types its compass command, steps its terminal to the other console and back, and must read
// the answer there still. Before that, muted by the host, it types a line no command names and then `time`: it must be
// told the first was refused, and slot 2 must read only the second.

#include "coop/comms/mute_notice.h"             // DevReceived
#include "coop/dev/sat_console_drill_holds.h"  // DrillPanels, EnterConsole, HoldsConsole
#include "coop/moderation/mute.h"
#include "coop/net/protocol.h"                  // MuteNoticeWhat
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "console_drill_detail.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/desk/sat_console.h"

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <string>

namespace coop::dev::console_drill::detail::print {
namespace {

namespace CD = coop::dev::sat_console_drill;
namespace DS = ue_wrap::device_screen;
namespace SC = ue_wrap::sat_console;
namespace M  = coop::moderation;
namespace MN = coop::mute_notice;

constexpr const wchar_t* kUnknown[] = {L"drill.nope0", L"drill.nope1"};  // by the typist's slot
constexpr const wchar_t* kOwnPrint = L"tracks cleared";
constexpr const wchar_t* kHelpPrint = L"debug metalog_out";
constexpr const wchar_t* kTimePrint = L"Current time";
constexpr const wchar_t* kViewLine = L"sv.target reset";  // the typist's own: it clears its compass
constexpr const wchar_t* kViewPrint = L"Server reset";
constexpr const wchar_t* kMutedLine = L"drill.muted";  // no command names it
constexpr uint64_t kPaceGapMs = 1100;                  // past the host's window of a typist's lines
constexpr long long kMuteSeconds = 600;                // a run that stops half way leaves no lasting mute
constexpr size_t kLineCount = 4;
constexpr uint32_t kReadUnknown = 1, kReadHelp = 2, kReadOwn = 4;

int g_step = 0;        // HOST
size_t g_line = 0;     // the typist: the next of its lines
uint64_t g_typedAt = 0;  // the typist: when its last line went
uint32_t g_refused = 0;  // slot 1: the refusals told before its muted line
uint32_t g_told = 0;     // HOST: slot 1's word that it was told
std::string g_muted;     // HOST: who the drill muted, until it lifts that

// The console typed at: the second of the drill's two, or the first where the second is the ROOT console, whose lines
// carry the alerts.
void* Console() {
    void* first = nullptr;
    void* second = nullptr;
    if (!CD::DrillPanels(first, second)) return nullptr;
    return second != SC::RootPanel() ? second : first;
}

// The drill's other console: the one of its two that is not typed at.
void* Other() {
    void* first = nullptr;
    void* second = nullptr;
    if (!CD::DrillPanels(first, second)) return nullptr;
    return Console() == second ? first : second;
}

// Type the typist's lines, one once the terminal is free of the one before. True when the last is typed.
bool TypeLines(int typist) {
    void* const term = SC::LocalTerminal();
    bool busy = false;
    if (!term || !SC::ReadProcessing(term, busy) || busy) return false;
    const wchar_t* const lines[kLineCount] = {L"rd.clearTrack", kUnknown[typist], L"debug help", L"time"};
    SC::RunCommand(term, lines[g_line]);
    g_typedAt = ::GetTickCount64();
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

// HOST: its own mute of slot 1, with an end.
bool MuteSlot1(coop::net::Session& s) {
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(1);
    const long long end = static_cast<long long>(std::time(nullptr)) + kMuteSeconds;
    if (!row.occupied() || M::mute::Mute(M::TokenFor(1, row.playerNo, row.bornGeneration), end, nullptr, "") !=
                               M::ModResult::Done)
        return false;
    g_muted = s.ProvedGuidForSlot(1);
    return true;
}

// Slot 1, muted: the line no command names, then one the console knows. True once that one's answer is on its
// terminal and it has said whether it was told of the refusal, which is sent before the answer.
bool TypeMuted(coop::net::Session& s, void* term, int& step) {
    bool busy = false;
    if (step < 2) {
        if (!SC::ReadProcessing(term, busy) || busy) return false;
        if (step == 0) {
            if (::GetTickCount64() - g_typedAt < kPaceGapMs) return false;  // the host would answer "busy"
            g_refused = MN::DevReceived(coop::net::MuteNoticeWhat::LineRefused);
        }
        const wchar_t* const line = step == 0 ? kMutedLine : L"time";
        SC::RunCommand(term, line);
        UE_LOGI("[CONSOLE-DRILL] typed '%ls'", line);
        ++step;
        return false;
    }
    std::wstring log;
    if (!SC::ReadLog(term, log)) return false;
    const size_t echo = log.find(kMutedLine);
    if (echo == std::wstring::npos || log.find(kTimePrint, echo) == std::wstring::npos) return false;
    Say(s, Word::PrintTold, MN::DevReceived(coop::net::MuteNoticeWhat::LineRefused) > g_refused ? 1 : 0);
    return true;
}

// Slot 1: its own command at the console, then the terminal turned to the other console and back, each step once the
// lines it waits for stand on the terminal. True when it has said whether the answer is still there.
bool StepAwayAndBack(coop::net::Session& s, void* term, int& step) {
    void* const console = Console();
    void* const other = Other();
    std::wstring log;
    if (!console || !other || !SC::ReadLog(term, log)) return false;
    const bool answer = log.find(kViewPrint) != std::wstring::npos;
    if (step == 0) {
        bool busy = false;
        if (!SC::ReadProcessing(term, busy) || busy) return false;
        SC::RunCommand(term, kViewLine);
        UE_LOGI("[CONSOLE-DRILL] typed '%ls'", kViewLine);
        step = 1;
    } else if (step == 1) {
        if (answer && SC::WriteUsed(term, other)) step = 2;
    } else if (step == 2) {
        if (!answer && SC::WriteUsed(term, console)) step = 3;  // the other console's lines stand
    } else if (log.find(kTimePrint) != std::wstring::npos) {  // the console's own are back: `time` was typed only there
        Say(s, Word::PrintViewed, answer ? 1 : 0);
        return true;
    }
    return false;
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
        if (!MuteSlot1(s)) return Invalid("the host could not mute slot 1");
        SayTo(s, 1, Word::PrintMutedType);
        Enter("slot 1's two lines while muted");
        g_step = 3;
        break;
    case 3:
        if (!Take(Word::PrintTold, 1, g_told)) return;
        SayTo(s, 2, Word::PrintMutedRead);
        Enter("slot 2's reading of the muted player's lines");
        g_step = 4;
        break;
    case 4:
        if (!Take(Word::PrintMutedSeen, 2, v)) return;
        Release();
        if (!Judge(Check::Mute, g_told != 0 && v == 0, "slot 1, muted, typed a line no command names and then `time`: "
                   "told of the refusal %u, slot 2 read the first %u", g_told, v) ||
            !Close(Check::Mute))
            return;
        SayTo(s, 1, Word::PrintLeave);
        Enter("slot 1's leaving of the console");
        g_step = 5;
        break;
    case 5:
        if (CD::HoldsConsole(console, 1)) return;
        SayTo(s, 1, Word::PrintView);
        Enter("slot 1's return to the console");
        g_step = 6;
        break;
    case 6:
        if (!Take(Word::PrintViewed, 1, v)) return;
        if (!Judge(Check::View, v != 0, "slot 1 typed a command of its own, stepped to the other console and back: its "
                   "terminal holds the answer %u", v) ||
            !Close(Check::View))
            return;
        if (!CD::EnterConsole(console)) return Invalid("the host could not enter the console");
        Enter("the host's hold of the console");
        g_step = 7;
        break;
    case 7:
        if (!CD::HoldsConsole(console, 0)) return;
        SayTo(s, 2, Word::PrintRead, 0);
        Enter("slot 2's reading of the host's lines");
        g_step = 8;
        break;
    case 8:
        if (TypeLines(0)) g_step = 9;
        break;
    case 9:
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
    case Word::PrintMutedType:
        return TypeMuted(s, term, step);
    case Word::PrintMutedRead: {
        std::wstring log;
        // `time`, typed after the muted line, is out: that line would have been here before it.
        if (!SC::ReadLog(term, log) || log.find(kTimePrint) == std::wstring::npos) return false;
        Say(s, Word::PrintMutedSeen, log.find(kMutedLine) != std::wstring::npos ? 1 : 0);
        SC::WriteLog(term, L"");
        return true;
    }
    case Word::PrintLeave:
        DS::ForceExitInterface(me);
        return true;
    case Word::PrintView:
        return StepAwayAndBack(s, term, step);
    default:
        return true;
    }
}

void Release() {
    if (!g_muted.empty()) M::mute::Unmute(g_muted.c_str(), "");
    g_muted.clear();
}

void Reset() {
    g_step = 0;
    g_line = 0;
    g_typedAt = 0;
    g_refused = 0;
    g_told = 0;
}

}  // namespace coop::dev::console_drill::detail::print
