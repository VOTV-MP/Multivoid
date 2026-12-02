// coop/interactables/sat_console_terminals.h -- HOST: the terminal each SAT console runs on.
//
// A line typed at a console runs on that console's terminal whoever typed it, the host included, so two consoles
// never wait on each other, and a console's command and its lines are that console's whoever leaves. A terminal is
// made on its console's first line, lasts while the session does and its world stays current; the session's end
// discards each, its command stopping there. What a terminal's console tells the peers (its level, its lines) goes
// out through the sink sat_console_sync sets, so this file holds no wire. Game thread.

#pragma once

#include "ue_wrap/core/gc_pin.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::sat_console_terminals {

constexpr int32_t kNoDish = -1;          // init with no dish: the ROOT console
constexpr size_t kMaxLogChars = 8192;    // fixLog keeps 3000; `debug rules` prints a few thousand at once

struct Terminal {
    std::wstring panel;
    ue_wrap::GcPin pin;
    void*   world = nullptr;  // the world it was made in, when known
    bool    busySent = false; // the busy level last told
    bool    haveContext = false;
    int32_t dish = kNoDish;
    std::wstring name;
    std::wstring logSent;     // the lines last told
    std::chrono::steady_clock::time_point nextShow{};
    std::wstring running;     // the line it runs, until its busy flag falls
    // What changed since the lane last read it, marked by the terminal's own watches: a print (writeToLog) marks
    // its lines, the end of a body (enterCommand or the ubergraph, which every latent continuation resumes) its
    // busy flag, the only places either changes.
    bool logDirty = false;
    bool busyDirty = true;
    std::chrono::steady_clock::time_point busySince{};
};

// What a console tells the peers: its busy level, and its printed lines.
struct Sink {
    void (*busy)(const std::wstring& panel, bool busy) = nullptr;
    void (*show)(const std::wstring& panel, const std::wstring& log) = nullptr;
};
void SetSink(const Sink& sink);

// A client's text, as the host's log shows it: printable characters only, so a line cannot forge one.
std::wstring Printable(const std::wstring& s);

std::vector<Terminal>& All();
Terminal* ByObject(void* obj);
Terminal* ByPanel(const std::wstring& panel);

// A console's terminal, made on its first line. At the cap, an idle terminal gives way; with none, null.
Terminal* TerminalFor(const std::wstring& panel);

// Unpin a terminal and stop what it runs; its console, if it was busy, is told it is not.
void DiscardAt(size_t i);
void DiscardAll();      // the session's end: every terminal, the last made first
void ForgetHistory();   // the lines kept for a console whose terminal went

// Whether a terminal stands in the context a line names. A dish index that does not resolve yet, or a
// context whose init fails, answers the line err rather than running it against none; nothing is kept,
// so the next line with the same index tries again. An index past the host's dishes is no dish at all.
enum class Context { Ready, NotYet, Bad };
Context ApplyContext(Terminal& t, int32_t dish, const std::wstring& name);

// Each console's level and lines, read only when its watches marked them and sent as they change, its lines at most
// four times a second. A console busy past its bound is stuck: its terminal goes, its lines kept for the next.
void HostTellConsoles();

}  // namespace coop::sat_console_terminals
