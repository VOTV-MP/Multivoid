// coop/interactables/sat_console_terminals.cpp -- see coop/interactables/sat_console_terminals.h.

#include "coop/interactables/sat_console_terminals.h"

#include "coop/config/config.h"  // [dev] the lock's bound, shortened for a drill

#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/console_desk.h"  // Instance: the desk a host terminal names as its panel
#include "ue_wrap/desk/dish.h"          // DishByIndex, Count
#include "ue_wrap/desk/sat_console.h"
#include "ue_wrap/engine/world_identity.h"

#include <cstdlib>
#include <map>

namespace coop::sat_console_terminals {
namespace {

namespace SC = ue_wrap::sat_console;
namespace WI = ue_wrap::world_identity;
using Clock = std::chrono::steady_clock;

constexpr size_t kMaxTerminals = 32;    // kept terminals, one a console, while the session lasts
constexpr auto   kShowEvery    = std::chrono::milliseconds(250);  // a console's lines are sent this often at most
// A console busy longer than this is stuck: its terminal is discarded, which stops its command and frees its lock.
// The longest command, sd.calall, takes well under a minute; VOTVCOOP_SAT_LOCK_TIMEOUT_S shortens it for a drill.
constexpr int64_t kStuckAfterSecs = 600;

Sink g_sink;
// A console's lines last told, kept when its terminal goes, so the one made after it starts from them.
std::map<std::wstring, std::wstring> g_history;
std::vector<Terminal> g_terms;

void TellBusy(const std::wstring& panel, bool busy) {
    if (g_sink.busy) g_sink.busy(panel, busy);
}

void TellShow(const std::wstring& panel, const std::wstring& log) {
    if (g_sink.show) g_sink.show(panel, log);
}

void Discard(Terminal& t) {
    void* term = t.pin.Raw();
    if (t.busySent) TellBusy(t.panel, false);
    t.pin.Release();
    SC::DiscardTerminal(term);
}

int64_t StuckAfterSecs() {
    static const int64_t v = [] {
        const std::string e = coop::config::ReadEnv("VOTVCOOP_SAT_LOCK_TIMEOUT_S");
        const long n = e.empty() ? 0 : std::strtol(e.c_str(), nullptr, 10);
        return n > 0 ? static_cast<int64_t>(n) : kStuckAfterSecs;
    }();
    return v;
}

}  // namespace

void SetSink(const Sink& sink) {
    g_sink = sink;
}

std::wstring Printable(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) out.push_back(ch < 0x20 || ch == 0x7F ? L'?' : ch);
    return out;
}

std::vector<Terminal>& All() {
    return g_terms;
}

Terminal* ByObject(void* obj) {
    if (!obj) return nullptr;
    for (Terminal& t : g_terms)
        if (t.pin.Raw() == obj) return &t;
    return nullptr;
}

Terminal* ByPanel(const std::wstring& panel) {
    for (Terminal& t : g_terms)
        if (t.panel == panel) return &t;
    return nullptr;
}

void DiscardAt(size_t i) {
    Discard(g_terms[i]);
    g_terms.erase(g_terms.begin() + static_cast<std::ptrdiff_t>(i));
}

void DiscardAll() {
    while (!g_terms.empty()) DiscardAt(g_terms.size() - 1);
}

void ForgetHistory() {
    g_history.clear();
}

Terminal* TerminalFor(const std::wstring& panel) {
    if (Terminal* t = ByPanel(panel)) return t;
    if (g_terms.size() >= kMaxTerminals) {
        for (size_t i = 0; i < g_terms.size(); ++i) {
            bool busy = true;
            if (SC::ReadProcessing(g_terms[i].pin.Raw(), busy) && !busy) {
                DiscardAt(i);
                break;
            }
        }
        if (g_terms.size() >= kMaxTerminals) return nullptr;
    }
    void* desk = ue_wrap::console_desk::Instance();
    void* term = desk ? SC::CreateTerminal(desk) : nullptr;
    Terminal made;
    if (!term || !made.pin.Pin(term) || !SC::WritePanel(term, desk)) {
        made.pin.Release();
        SC::DiscardTerminal(term);
        return nullptr;
    }
    made.panel = panel;
    made.world = WI::CurrentWorld();  // null while unknown: the world term then fails open
    // A console whose last terminal was discarded starts from that one's lines.
    if (auto it = g_history.find(panel); it != g_history.end() && SC::WriteLog(term, it->second))
        made.logSent = it->second;
    g_terms.push_back(std::move(made));
    UE_LOGI("sat_console: HOST made console '%ls''s terminal (%zu kept)", panel.c_str(), g_terms.size());
    return &g_terms.back();
}

Context ApplyContext(Terminal& t, int32_t dish, const std::wstring& name) {
    if (t.haveContext && dish == t.dish && name == t.name) return Context::Ready;
    void* d = nullptr;
    if (dish >= 0) {
        d = ue_wrap::dish::DishByIndex(dish);
        if (!d) {
            const int32_t count = ue_wrap::dish::Count();
            return count > 0 && dish >= count ? Context::Bad : Context::NotYet;
        }
    }
    // An init that fails may have set part of the context: nothing is kept, so the next line inits again.
    t.haveContext = false;
    if (!SC::CallInit(t.pin.Raw(), name, false, d)) return Context::NotYet;
    t.haveContext = true;
    t.dish = dish;
    t.name = name;
    return Context::Ready;
}

void HostTellConsoles() {
    const auto now = Clock::now();
    for (size_t i = 0; i < g_terms.size();) {
        Terminal& t = g_terms[i];
        void* term = t.pin.Raw();
        if (t.busyDirty) {
            t.busyDirty = false;
            bool busy = false;
            if (SC::ReadProcessing(term, busy)) {
                if (!busy && !t.running.empty()) {
                    UE_LOGI("sat_console: HOST console '%ls' finished '%s'", t.panel.c_str(), ue_wrap::log::Text(Printable(t.running)).c_str());
                    t.running.clear();
                }
                if (busy != t.busySent) {
                    t.busySent = busy;
                    if (busy) t.busySince = now;
                    TellBusy(t.panel, busy);
                }
            }
        }
        if (t.logDirty && now >= t.nextShow) {
            t.logDirty = false;
            std::wstring log;
            if (SC::ReadLog(term, log) && log != t.logSent) {
                if (log.size() > kMaxLogChars) log.erase(0, log.size() - kMaxLogChars);
                t.logSent = log;
                g_history[t.panel] = log;
                t.nextShow = now + kShowEvery;
                TellShow(t.panel, log);
            }
        }
        if (t.busySent && now - t.busySince >= std::chrono::seconds(StuckAfterSecs())) {
            UE_LOGW("sat_console: HOST console '%ls' busy for %lld s running '%s' -- its terminal stopped, its lock freed",
                    t.panel.c_str(), static_cast<long long>(StuckAfterSecs()), ue_wrap::log::Text(Printable(t.running)).c_str());
            DiscardAt(i);
            continue;
        }
        ++i;
    }
}

}  // namespace coop::sat_console_terminals
