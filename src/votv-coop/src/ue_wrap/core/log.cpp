#include "ue_wrap/core/log.h"

#include "ue_wrap/core/paths.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdarg>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <cstring>
#include <string>
#include <ctime>
#include <locale.h>
#include <memory>
#include <mutex>
#include <new>

namespace ue_wrap::log {
namespace {

// A UTF-8 locale used for formatting only, never installed process-wide. The formatter's
// wide-to-narrow conversion goes through the C locale, whose default encodes nothing above
// ASCII: the call returns -1 and the runtime leaves the buffer empty, so a line naming a
// non-ASCII peer would vanish whole, not truncate. A created locale with the locale-taking
// formatter keeps the fix to this call; the global setter is wrong here, since we are injected
// into someone else's process and the character-type category is runtime state the game also
// reads. Character type only: the all-categories form drags the numeric category along, so on
// a Russian-locale machine every float in the log would print with a comma decimal, and
// hundreds of log sites carry a float the smoke driver parses.
_locale_t Utf8Locale() {
    static _locale_t loc = ::_create_locale(LC_CTYPE, ".UTF-8");
    return loc;
}

FILE* g_file = nullptr;
CRITICAL_SECTION g_lock;
std::once_flag g_lockOnce;
bool g_opened = false;

// The paths EnsureOpen settled on: the live log, and the file the previous run's log was kept as.
// Guarded by g_lock. Fixed arrays, not strings: EnsureOpen runs inside Write, which never throws,
// and holds the lock while it copies.
wchar_t g_livePath[MAX_PATH] = {};
wchar_t g_prevPath[MAX_PATH] = {};

// The staleness bound for buffered info lines, and the flusher that keeps it. The runtime buffers info lines, and a
// game that hangs or is killed loses every line since the last sync, precisely the window a post-mortem needs: the
// hung flatgrass logs ended mid-line, about 4 KB short, because a bound that rides a write never fires while the game
// thread is stuck. The invariant: a dirty buffer reaches the disk within kFlushIntervalMs, quiet or not, whoever
// writes. A flusher thread, started once with the file, wakes every interval and syncs only when a line was written
// since the last sync (g_dirty), so a quiet log costs one wake per interval and no sync. Warnings and errors still
// flush at once. Not a per-line flush: tens of synchronous syncs per second during a burst visibly tank the frame
// rate. The thread is never stopped (the file is never closed, log.h) and writes no line of its own. All of this
// state is guarded by g_lock.
constexpr DWORD kFlushIntervalMs = 1000;
bool g_dirty = false;
// Set once by BeginProcessExit, read by every writer without the lock.
std::atomic<bool> g_exiting{false};

// The writer's and the flusher's take of g_lock. At process exit every other thread is already dead, and the flusher may
// have died holding the lock mid-sync: the exit path never blocks on it, takes it only when free, and drops its write when
// it is not (the lines already synced are all the file will hold).
bool TakeLock() {
    if (g_exiting.load(std::memory_order_acquire)) return g_file && ::TryEnterCriticalSection(&g_lock);
    ::EnterCriticalSection(&g_lock);
    return true;
}
// The line stamps are the local clock's time of day alone, so the file says which day and which offset from UTC they
// are: once in its header and again on the line where either changes (midnight, a daylight-saving shift). Under g_lock.
int g_clockHour = -1;      // the last line's local hour and DST flag (hour * 2 + isdst): the date and offset are
                           // looked at when it changes, so a DST fall-back's repeated hour is a change too
long g_clockKey = -1;      // the date and offset last written, as one number

// The local date and its offset from UTC, as "YYYY-MM-DD UTC+HH:MM", and the pair as one number.
long ClockOf(std::time_t now, const std::tm& local, char* out, size_t n) {
    std::tm copy = local;
    const long offsetMin = static_cast<long>((_mkgmtime(&copy) - now) / 60);
    const long a = offsetMin < 0 ? -offsetMin : offsetMin;
    std::snprintf(out, n, "%04d-%02d-%02d UTC%c%02ld:%02ld", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                  offsetMin < 0 ? '-' : '+', a / 60, a % 60);
    return (static_cast<long>(local.tm_year) * 400 + local.tm_yday) * 2000 + (offsetMin + 1000);
}

// The optional log sink, the in-game console; atomic, so setting it is lock-free against a
// write.
std::atomic<Sink> g_sink{nullptr};

// Readers may tail the live log; other processes must not rename or truncate it.
FILE* OpenShared(const wchar_t* path) {
    HANDLE h = ::CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return nullptr;
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(h), _O_WRONLY | _O_TEXT);
    if (fd < 0) { ::CloseHandle(h); return nullptr; }
    FILE* f = _fdopen(fd, "w");
    if (!f) _close(fd);
    return f;
}

// Build the log path in the game exe's directory: the filename is the VOTVCOOP_LOG env var if
// set, else multivoid.log (per-process names for multi-instance tests). Anchored on the exe
// directory, the install's one real home; the DLL's own directory is loader-dependent and
// virtualised under the shim loader.
void LogPath(wchar_t (&out)[MAX_PATH]) {
    out[0] = L'\0';
    const std::wstring dir = paths::ExeDir();
    if (!dir.empty()) {
        wcscpy_s(out, dir.c_str());
        wcscat_s(out, L"\\");
    }
    wchar_t name[64] = {};
    if (::GetEnvironmentVariableW(L"VOTVCOOP_LOG", name, 64) == 0 || name[0] == L'\0')
        wcscpy_s(name, L"multivoid.log");
    wcscat_s(out, name);
}

// The flusher: syncs the file when a line was written since the last sync. No engine call, no log call.
DWORD WINAPI FlusherMain(LPVOID) {
    for (;;) {
        ::Sleep(kFlushIntervalMs);
        ::EnterCriticalSection(&g_lock);
        if (g_dirty && g_file) {
            std::fflush(g_file);
            g_dirty = false;
        }
        ::LeaveCriticalSection(&g_lock);
    }
}

void EnsureOpen() {
    // Initialise the lock exactly once, even if Write is called from several threads before
    // Init; a plain-bool double check would let two threads initialise the critical section
    // concurrently.
    std::call_once(g_lockOnce, [] { ::InitializeCriticalSection(&g_lock); });
    ::EnterCriticalSection(&g_lock);
    if (!g_opened) {
        wchar_t path[MAX_PATH] = {};
        LogPath(path);
        // Preserve a closed run's log. A live writer denies rename and forces the PID fallback.
        {
            wchar_t prev[MAX_PATH] = {};
            wcscpy_s(prev, path);
            const size_t plen = wcslen(prev);
            if (plen > 4 && _wcsicmp(prev + plen - 4, L".log") == 0) {
                prev[plen - 4] = L'\0';
                wcscat_s(prev, L".prev.log");
            } else {
                wcscat_s(prev, L".prev");
            }
            if (::MoveFileExW(path, prev, MOVEFILE_REPLACE_EXISTING)) wcscpy_s(g_prevPath, prev);
            g_file = OpenShared(path);
            if (g_file) wcscpy_s(g_livePath, path);
        }
        // This also covers an overlapping older build that does not share delete access.
        if (!g_file) {
            g_prevPath[0] = L'\0';
            wchar_t alt[MAX_PATH];
            wcscpy_s(alt, path);
            const size_t alen = wcslen(alt);
            if (alen > 4 && _wcsicmp(alt + alen - 4, L".log") == 0) alt[alen - 4] = L'\0';
            wchar_t suffix[32];
            swprintf_s(suffix, L".%lu.log", static_cast<unsigned long>(::GetCurrentProcessId()));
            wcscat_s(alt, suffix);
            g_file = OpenShared(alt);
            if (g_file) {
                wcscpy_s(g_livePath, alt);
            }
        }
        if (g_file) {
            std::fprintf(g_file, "==== Multivoid log ====\n");
            std::fprintf(g_file, "%s\n", kLogFormatLine);
            std::fprintf(g_file, "process %lu\n", static_cast<unsigned long>(::GetCurrentProcessId()));
            const std::time_t now = std::time(nullptr);
            std::tm tm{};
            localtime_s(&tm, &now);
            char clock[48] = {};
            g_clockKey = ClockOf(now, tm, clock, sizeof(clock));
            g_clockHour = tm.tm_hour * 2 + (tm.tm_isdst > 0 ? 1 : 0);
            std::fprintf(g_file, "clock %s (each line's stamp is this local time of day)\n", clock);
            // Once, at the first successful open (g_opened latches this branch). The sink must not log, so a refused
            // thread is said in the file directly.
            if (HANDLE t = ::CreateThread(nullptr, 0, FlusherMain, nullptr, 0, nullptr)) {
                ::CloseHandle(t);
            } else {
                std::fprintf(g_file, "log: the flusher thread did not start (error %lu); info lines flush on warnings only\n",
                             static_cast<unsigned long>(::GetLastError()));
                std::fflush(g_file);
            }
            g_dirty = true;
        }
        g_opened = true;
    }
    ::LeaveCriticalSection(&g_lock);
}

const char* Tag(Level l) {
    switch (l) {
        case Level::Warn: return "WARN";
        case Level::Error: return "ERROR";
        default: return "INFO";
    }
}

// The Capture alive on this thread, if any: the one TLS read a Write makes.
thread_local Capture* t_capture = nullptr;

int SlotOf(Level level) { return level == Level::Info ? 0 : level == Level::Warn ? 1 : 2; }

}  // namespace

void BeginProcessExit() { g_exiting.store(true, std::memory_order_release); }

void Flush() {
    if (!g_exiting.load(std::memory_order_acquire)) EnsureOpen();
    if (!g_file || !TakeLock()) return;
    std::fflush(g_file);
    g_dirty = false;
    ::LeaveCriticalSection(&g_lock);
}

void SetSink(Sink sink) { g_sink.store(sink, std::memory_order_release); }

std::wstring CurrentPath() {
    EnsureOpen();
    wchar_t copy[MAX_PATH];
    ::EnterCriticalSection(&g_lock);
    wcscpy_s(copy, g_livePath);
    ::LeaveCriticalSection(&g_lock);
    return copy;
}

std::wstring BasePath() {
    wchar_t path[MAX_PATH] = {};
    LogPath(path);
    return path;
}

std::wstring PreviousPath() {
    EnsureOpen();
    wchar_t copy[MAX_PATH];
    ::EnterCriticalSection(&g_lock);
    wcscpy_s(copy, g_prevPath);
    ::LeaveCriticalSection(&g_lock);
    return copy;
}

// The marks are for the bug-report redactor, which replaces every marked span with a token; the
// callers are the log sites that print a peer's address or name, a dial text, a non-project
// endpoint or text a person wrote. The delimiters, and the bytes that end a line or a C string,
// are replaced inside the value so no value can close its own mark early or cut the line short.
static std::string Mark(const char* open, std::string_view value) {
    std::string out;
    out.reserve(std::strlen(open) + value.size() + sizeof(kAddrClose));
    out += open;
    for (size_t i = 0; i < value.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(value[i]);
        const bool bracket = c == 0xE2 && i + 2 < value.size() &&
                             static_cast<unsigned char>(value[i + 1]) == 0x9F &&
                             (static_cast<unsigned char>(value[i + 2]) == 0xA8 ||
                              static_cast<unsigned char>(value[i + 2]) == 0xA9);
        if (bracket) {
            out += '?';
            i += 2;
        } else if (c < 0x20) {
            out += '?';
        } else {
            out += static_cast<char>(c);
        }
    }
    out += kAddrClose;
    return out;
}

// UTF-16 as UTF-8; a surrogate with no partner is '?', which no encoder may write.
static std::string Utf8Of(std::wstring_view w) {
    std::string out;
    out.reserve(w.size());
    for (size_t i = 0; i < w.size(); ++i) {
        uint32_t cp = static_cast<uint16_t>(w[i]);
        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < w.size() &&
            static_cast<uint16_t>(w[i + 1]) >= 0xDC00 && static_cast<uint16_t>(w[i + 1]) <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + (static_cast<uint16_t>(w[i + 1]) - 0xDC00);
            ++i;
        } else if (cp >= 0xD800 && cp <= 0xDFFF) {
            out += '?';
            continue;
        }
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    return out;
}

std::string Addr(std::string_view value) { return Mark(kAddrOpen, value); }
std::string Name(std::string_view value) { return Mark(kNameOpen, value); }
std::string Name(std::wstring_view value) { return Mark(kNameOpen, Utf8Of(value)); }
std::string Text(std::string_view value) { return Mark(kTextOpen, value); }
std::string Text(std::wstring_view value) { return Mark(kTextOpen, Utf8Of(value)); }

size_t StripMarks(std::string_view line, char* out, size_t cap) {
    if (cap == 0) return 0;
    constexpr size_t kOpenLen = sizeof(kAddrOpen) - 1, kCloseLen = sizeof(kAddrClose) - 1;
    size_t n = 0;
    bool inside = false;
    for (size_t i = 0; i < line.size() && n + 1 < cap;) {
        const std::string_view rest = line.substr(i);
        if (rest.substr(0, kOpenLen) == kAddrOpen || rest.substr(0, kOpenLen) == kNameOpen ||
            rest.substr(0, kOpenLen) == kTextOpen) {
            inside = true;
            i += kOpenLen;
        } else if (inside && rest.substr(0, kCloseLen) == kAddrClose) {
            inside = false;
            i += kCloseLen;
        } else {
            out[n++] = line[i++];
        }
    }
    out[n] = '\0';
    return n;
}

// The line the formatter would write, as a string, for the capture that holds it instead. A line the formatter cannot
// finish is its format string with a marker.
static std::string FormatV(const char* fmt, va_list args) {
    va_list measure;
    va_copy(measure, args);
    const _locale_t loc = Utf8Locale();
    // The non-secure locale variants, for the reason WriteV gives: a malformed specifier must not fast-fail the process.
#pragma warning(suppress : 4996)
    const int need = loc ? ::_vscprintf_l(fmt, loc, measure) : std::vsnprintf(nullptr, 0, fmt, measure);
    va_end(measure);
    if (need < 0) return std::string(fmt) + " [args unformattable]";
    std::string out(static_cast<size_t>(need) + 1, '\0');
#pragma warning(suppress : 4996)
    const int wrote = loc ? ::_vsnprintf_l(out.data(), out.size(), fmt, loc, args)
                          : std::vsnprintf(out.data(), out.size(), fmt, args);
    out.resize(wrote < 0 ? 0 : static_cast<size_t>(wrote < need ? wrote : need));
    return out;
}

// The write itself, file and sink: never held.
static void EmitV(Level level, const char* fmt, va_list args0) {
    if (!g_exiting.load(std::memory_order_acquire)) EnsureOpen();
    if (!g_file) return;

    // Format the message body once into a local buffer, so it can go to the file and to the sink
    // without re-running the formatter. A line under 1 KB (the common case) takes one stack
    // format; a longer one the formatter can finish is measured and written whole from `whole`,
    // so its address mark is never split. A line the formatter cannot finish (a conversion
    // stop), or whose whole buffer the heap refuses, is still cut to the stack buffer by the
    // trim below.
    char msg[1024];
    // Write never throws, so the whole-line buffer is a nothrow allocation: a refusal leaves
    // `whole` empty and the line takes the stack buffer and the trim.
    std::unique_ptr<char[]> whole;
    // Not a full zero-initialisation: that clears a kilobyte on every log line. One byte is all
    // the failure paths below need, and without it the first byte and the length scan read
    // uninitialised stack whenever the formatter returns without writing.
    msg[0] = '\0';
    va_list args;
    va_copy(args, args0);
    // Two copies, taken before the first format consumes the list: one to measure a line that did
    // not fit, one to format it again at its real length.
    va_list measure;
    va_copy(measure, args);
    va_list again;
    va_copy(again, args);
    int wrote = -1;
    if (_locale_t loc = Utf8Locale()) {
        // The non-secure locale variant, deliberately: the secure one routes a malformed conversion
        // specifier to the runtime's invalid-parameter handler, a fast-fail that bypasses SEH, so
        // no frame guard or per-callback wrapper in the mod could catch it and a logging typo would
        // kill the game. The non-secure variant prints the bad specifier and carries on; it does
        // not terminate on truncation, so the last byte is reserved and terminated here.
#pragma warning(suppress : 4996)  // "_vsnprintf_s_l is safer" -- see above: it is
        wrote = ::_vsnprintf_l(msg, sizeof(msg) - 1, fmt, loc, args);  // not, it FASTFAILS
        if (wrote < 0 && msg[0] != '\0') {
            // Truncated, or stopped at a conversion. The measure tells them apart: a length means
            // the line is formattable whole; -1 means a conversion stop, which the trim below
            // keeps as it was.
            const int need = ::_vscprintf_l(fmt, loc, measure);
            if (need >= 0) {
                const size_t size = static_cast<size_t>(need) + 1;
                whole.reset(new (std::nothrow) char[size]);
#pragma warning(suppress : 4996)
                if (whole && ::_vsnprintf_l(whole.get(), size, fmt, loc, again) < 0) whole.reset();
                if (whole) whole[need] = '\0';
            }
        }
    } else {
        wrote = std::vsnprintf(msg, sizeof(msg), fmt, args);
        if (wrote >= static_cast<int>(sizeof(msg))) {
            const size_t size = static_cast<size_t>(wrote) + 1;
            whole.reset(new (std::nothrow) char[size]);
            if (whole && std::vsnprintf(whole.get(), size, fmt, again) < 0) whole.reset();
        }
    }
    msg[sizeof(msg) - 1] = '\0';
    va_end(again);
    va_end(measure);
    va_end(args);
    // A line must never disappear because of its arguments: a conversion failure can leave the
    // buffer empty, and an empty message is indistinguishable from a bug that never logged. Fall
    // back to the format string, which names the site, the half worth keeping.
    if (whole) {
        // Formatted whole above: nothing to trim.
    } else if (wrote < 0 && msg[0] == '\0') {
        std::snprintf(msg, sizeof(msg), "%s [args unformattable]", fmt);
    } else if (wrote < 0 || wrote >= static_cast<int>(sizeof(msg))) {
        // Stopped mid-string (a conversion the formatter could not finish, or a line the heap
        // format above could not take). Drop a trailing UTF-8 sequence only if it is incomplete:
        // walking back past continuations and dropping the lead loses a whole valid character
        // every time.
        size_t n = std::strlen(msg);
        size_t lead = n;
        while (lead > 0 && (static_cast<unsigned char>(msg[lead - 1]) & 0xC0) == 0x80) --lead;
        if (lead > 0) {
            const unsigned char c = static_cast<unsigned char>(msg[lead - 1]);
            const size_t need = (c < 0x80)          ? 1
                              : ((c & 0xE0) == 0xC0) ? 2
                              : ((c & 0xF0) == 0xE0) ? 3
                              : ((c & 0xF8) == 0xF0) ? 4
                                                     : 1;   // stray continuation
            if (n - (lead - 1) < need) n = lead - 1;
        }
        msg[n] = '\0';
    }
    const char* const line = whole ? whole.get() : msg;

    char ts[32] = {};
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &now);
    std::strftime(ts, sizeof(ts), "%H:%M:%S", &tm);

    if (!TakeLock()) return;
    // A new local hour may be a new date or a new offset (midnight, a daylight-saving shift): said in a line of its own.
    if (tm.tm_hour * 2 + (tm.tm_isdst > 0 ? 1 : 0) != g_clockHour) {
        g_clockHour = tm.tm_hour * 2 + (tm.tm_isdst > 0 ? 1 : 0);
        char clock[48] = {};
        const long key = ClockOf(now, tm, clock, sizeof(clock));
        if (key != g_clockKey) {
            g_clockKey = key;
            std::fprintf(g_file, "[%s] [%-5s] log clock: %s\n", ts, Tag(Level::Info), clock);
        }
    }
    std::fprintf(g_file, "[%s] [%-5s] %s\n", ts, Tag(level), line);
    // Warnings and errors reach the disk at once. An info line rides the runtime's buffer and the flusher syncs it within
    // kFlushIntervalMs; a per-line flush costs tens of synchronous disk syncs per second during a burst.
    if (level != Level::Info) {
        std::fflush(g_file);
        g_dirty = false;
    } else {
        g_dirty = true;
    }
    ::LeaveCriticalSection(&g_lock);

    // Mirror to the sink outside our critical section, so the console's own lock can never be
    // held under ours (no lock-order inversion). The sink must not log. Not at process exit: the sink may take a lock
    // a dead thread holds.
    if (g_exiting.load(std::memory_order_acquire)) return;
    if (Sink s = g_sink.load(std::memory_order_acquire)) s(level, line);
}

void Write(Level level, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    if (Capture* const held = t_capture) {
        // Formatted in the log's own UTF-8 locale, so a wide string of a non-ASCII path reads the same held as written.
        std::string line = FormatV(fmt, args);
        ++held->counts_[SlotOf(level)];
        held->held_.emplace_back(std::move(line));
        if (held->held_.size() > Capture::kHeldLines) held->held_.pop_front();
    } else {
        EmitV(level, fmt, args);
    }
    va_end(args);
}

void WriteUncaptured(Level level, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    EmitV(level, fmt, args);
    va_end(args);
}

Capture::Capture() : previous_(t_capture) { t_capture = this; }

Capture::~Capture() { t_capture = previous_; }

void Capture::Clear() {
    for (int& c : counts_) c = 0;
    held_.clear();
}

int Capture::Count(Level level) const { return counts_[SlotOf(level)]; }

bool Capture::Holds(const char* text) const {
    for (const std::string& l : held_)
        if (l.find(text) != std::string::npos) return true;
    return false;
}

void Capture::PrintHeld(const char* heading) const {
    WriteUncaptured(Level::Error, "%s (the last %zu muted line(s)):", heading, held_.size());
    for (const std::string& l : held_) WriteUncaptured(Level::Error, "  | %s", l.c_str());
}

}  // namespace ue_wrap::log
