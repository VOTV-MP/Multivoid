// ue_wrap/core/log.h -- minimal levelled logger for the standalone mod.
//
// Writes to multivoid.log beside the game exe. The point is fast diagnosis:
// when the mod is brought up against a new game build and something is wrong,
// the log says exactly which primitive failed to resolve or validate, instead
// of a silent crash. Thread-safe. The process's first write opens the file and
// puts the header first, whichever thread writes it.
//
// There is deliberately no close: nothing sets the FILE* back to null once it is open, so the
// un-locked null test every Write() and Flush() starts with cannot race a teardown, and the
// process exit is what closes the handle. The flusher thread's one-second sync below is what makes that safe.

#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdio>   // printf, for UE_LOG_AT
#include <deque>
#include <string>
#include <string_view>

namespace ue_wrap::log {

enum class Level { Info, Warn, Error };

// printf-style (ANSI). Use %ls for wide strings (FName text is wide). Held instead of written while a Capture is alive
// on the calling thread.
void Write(Level level, const char* fmt, ...);
// The same line, written even while a Capture is alive on this thread: a selftest's own verdict (a failed check), which
// the capture must never hold.
void WriteUncaptured(Level level, const char* fmt, ...);

// A boot selftest drives refusals, replays and aborts on purpose, and the module under test says so on every one: those
// lines are no finding of the run, and in the process log they read as a production fault on every peer of every run.
// While a Capture is alive, every line the calling thread's Write (and so UE_LOG*) gets is held instead of written, never
// reaching the file or the sink: counted by level, and the last kHeldLines kept. A selftest asserts that the line it
// provoked WAS produced (Count, Holds), and a failing one calls PrintHeld. Clear starts a scenario.
//
// THREAD: the calling thread only (a thread_local), so another thread's real lines, a net or worker thread's, are
// never swallowed; the cost on every log call is one TLS read. A selftest whose lines come from a thread of its own
// holds them where they are made. Capture and use it on one thread. A Capture made while another is alive on the thread
// takes the lines until it ends, and the older one gets them again after.
class Capture {
public:
    static constexpr size_t kHeldLines = 20;

    Capture();
    ~Capture();
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;

    void Clear();
    int Count(Level level) const;
    // Whether a kept line contains `text`.
    bool Holds(const char* text) const;
    // Writes the kept lines at ERROR under a heading (uncaptured), which a failing scenario calls.
    void PrintHeld(const char* heading) const;

private:
    friend void Write(Level level, const char* fmt, ...);

    Capture* previous_;
    int counts_[3] = {};                 // per Level, since the last Clear
    std::deque<std::string> held_;       // the last kHeldLines lines
};

// Optional log SINK: a callback that receives every formatted line (level + the message
// body, WITHOUT the "[ts] [TAG] " prefix) in addition to the file write. The in-game
// console subscribes to this so it can mirror the mod's log (connect progress, errors,
// general output) on screen. ONE sink (last set wins; nullptr clears). Invoked OUTSIDE the
// log's critical section, so the sink may take its own lock; it MUST NOT call back into the
// logger (no UE_LOG* inside a sink -- it would not deadlock, but it would recurse the line).
// Keep it cheap (it runs on whatever thread logged, including hot paths).
using Sink = void (*)(Level level, const char* msg);
void SetSink(Sink sink);

// THE STANDING GUARANTEE: the log on disk is never more than one second behind the process, quiet or not. INFO
// rides the CRT's ~4 KB buffer for the performance reason in log.cpp, and a flusher thread started with the file
// syncs a dirty buffer every second, so an abnormal exit -- a kill, a crash, a hang whose game thread writes nothing --
// costs at most the lines written in the final second. Warnings and errors reach the disk at once. Making a
// post-mortem readable does not require calling Flush().
//
// Force the CRT stdio buffer to disk NOW, ahead of that bound. Worth it only when something
// EXTERNAL is about to read the file and cannot wait a second -- a test runner polling for a
// verdict line, or a boot milestone you want tailable at once. Do NOT call on a hot path: this
// is a synchronous disk sync, and avoiding per-line flushing is the whole point of the buffer.
void Flush();

// The process is exiting (DllMain's detach, under the loader lock, every other thread dead): from here a write or a flush
// takes the log's lock only when it is free, never waits for it, and drops its line when it is not, and the sink is not
// called. The flusher thread may have been killed holding the lock, and waiting on it would hang the exit. One-way.
void BeginProcessExit();

// The full paths of the live log and of the file the previous run's log was kept as (the live
// name with `.prev.log` for `.log`, `.prev` appended otherwise). The live log is the PID-named
// fallback (`multivoid.<PID>.log`) when another process of this install still writes the usual
// name, and then nothing was rotated: the previous path is empty unless THIS process kept a closed
// run's log. A fallback file is never rotated or removed; each one is an overlapped launch's whole
// log. The rig names its logs by the VOTVCOOP_LOG environment value, so no reader may hardcode
// `multivoid.log`: it asks here. Opens the log first, so the answer is the real one. Any thread.
std::wstring CurrentPath();
std::wstring PreviousPath();
// The path a process of this install writes while no other holds it: the exe directory's
// multivoid.log, or the VOTVCOOP_LOG name. The live log's third line names the process that writes
// it ("process <PID>"), so an overlapped launch can tell whose file the usual name is. Any thread.
std::wstring BasePath();

// The marks. A log line that prints a peer's address, a typed dial text, or an endpoint that is
// not the project's own wraps the value in Addr(); one that prints a player's name wraps it in
// Name(); one that prints text a person wrote or named (a lobby, a save slot, a reason, a hint
// sentence) wraps it in Text(). Each writes its open mark + value + kAddrClose, so the bug-report
// redactor finds the span by its delimiters, since none of the three has a shape a scanner can
// tell from the words around it. kLogFormatLine is line 2 of every log; bump the number when what
// is marked changes (a site that was unmarked and now marks), so a report never trusts an older
// log's marks.
inline constexpr char kAddrOpen[] = "\xE2\x9F\xA8" "addr:";  // U+27E8 + "addr:"
inline constexpr char kNameOpen[] = "\xE2\x9F\xA8" "name:";  // U+27E8 + "name:"
inline constexpr char kTextOpen[] = "\xE2\x9F\xA8" "text:";  // U+27E8 + "text:"
inline constexpr char kAddrClose[] = "\xE2\x9F\xA9";          // U+27E9, the close of all three
inline constexpr char kLogFormatLine[] = "log format 2";
// MTA and Source print a peer's address raw in the server's own log (CGame.cpp:1411,
// EventLog.cpp:73), and MTA's client log, uploaded with a crash (CCrashDumpWriter.cpp:2450), holds
// the server it dialled (CConnectManager.cpp:157). Ours holds every peer's address and name and
// leaves in a report, so the site marks them.
// Pure, any thread, no lock, no log call. In the value, the marks' own U+27E8 / U+27E9, every C0
// control (CR, LF and NUL among them) and, in a wide value, a lone surrogate become '?', so a
// value cannot end its own mark or its line. A wide value is written as UTF-8. Used as
// Name(x).c_str() with %s in a varargs: the mark goes on the value as printed, never on a copy a
// field width or a buffer has cut.
std::string Addr(std::string_view value);
std::string Name(std::string_view value);
std::string Name(std::wstring_view value);
std::string Text(std::string_view value);
std::string Text(std::wstring_view value);

// `line` with every mark's open and close removed and its value kept, written into out[0..cap)
// and NUL-terminated; returns the bytes written, without the NUL. For a reader that shows the line
// to a person (the in-game console). Never allocates, never logs, any thread.
size_t StripMarks(std::string_view line, char* out, size_t cap);

}  // namespace ue_wrap::log

// Write is variadic, so the compiler cannot match its format to its arguments, and a wide value under %s, or a marked
// (narrow) one under %ls, prints other bytes than the value and reads past its end. The branch that never runs hands both to
// printf, which it does check when the format is a literal or a constexpr array: a mismatch does not build (/we4477 and its kin, CMakeLists.txt).
#define UE_LOG_AT(level, ...) \
    (false ? static_cast<void>(::std::printf(__VA_ARGS__)) : ::ue_wrap::log::Write(level, __VA_ARGS__))
#define UE_LOGI(...) UE_LOG_AT(::ue_wrap::log::Level::Info, __VA_ARGS__)
#define UE_LOGW(...) UE_LOG_AT(::ue_wrap::log::Level::Warn, __VA_ARGS__)
#define UE_LOGE(...) UE_LOG_AT(::ue_wrap::log::Level::Error, __VA_ARGS__)
