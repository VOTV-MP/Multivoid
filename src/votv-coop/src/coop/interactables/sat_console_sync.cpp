// coop/interactables/sat_console_sync.cpp -- see coop/interactables/sat_console_sync.h.

#include "coop/interactables/sat_console_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the drills' reds

#include "coop/interactables/device_occupancy.h"  // HolderOf, SatClaimKey: who is at a console
#include "coop/interactables/sat_console_screen.h"  // the console this machine shows
#include "coop/interactables/sat_console_table.h"
#include "coop/interactables/sat_console_terminals.h"
#include "coop/items/save_record_wire.h"  // the blob's read and append primitives
#include "coop/moderation/mute.h"         // RefuseLine: the chat's gate, at the console too
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/voice/jam.h"  // the radios' jam reads the count `scrape` zeroes

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/desk/dish.h"          // IndexOf, DishByIndex, Count
#include "ue_wrap/desk/sat_console.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/engine/world_identity.h"

#include <atomic>
#include <chrono>
#include <deque>
#include <string>
#include <utility>
#include <vector>

namespace coop::sat_console_sync {
namespace {

namespace SC = ue_wrap::sat_console;
namespace T  = coop::sat_console_table;
namespace W  = coop::save_record_wire;
namespace GT = ue_wrap::game_thread;
namespace WI = ue_wrap::world_identity;
namespace TM = coop::sat_console_terminals;
using TM::Context;
using TM::kMaxLogChars;
using TM::kNoDish;
using TM::Printable;
using TM::Terminal;
namespace sg = ue_wrap::script_gate;
using Clock = std::chrono::steady_clock;
using coop::net::kMaxPeers;
using coop::net::ReliableKind;

// The blobs. A dish is named by its gamemode.dishs index, a console by its panel's placed actor's name.
constexpr uint8_t kOpLine = 0;  // typist -> host: [i32 dish][str name][str used panel][str line]
constexpr uint8_t kOpLog  = 1;  // host -> typist: [u8 bracketsType][str text], an answer to that typist alone
constexpr uint8_t kOpBusy = 2;  // host -> all: [str panel][u8 busy], a console's level, on each change and as a seed
constexpr uint8_t kOpShow = 3;  // host -> all: [str panel][str log], a console's printed lines, on change and as a seed
constexpr uint8_t kOpAlert = 4; // host -> all: [u8 bracketsType][str text], a broken-device alert for every terminal

constexpr size_t kMaxLineChars   = 255;   // MTA's clamp too; every command name is short
constexpr size_t kMaxNameChars   = 64;
constexpr int    kLinesPerWindow = 4;     // a person types slower: lines a typist may run per window
constexpr auto   kWindow         = std::chrono::seconds(1);
constexpr auto   kSpawnEvery     = std::chrono::seconds(2);  // a typist's spawn-on-every-call commands
constexpr size_t kOutboxCap      = 512;   // blobs owed to one slot while its sends are refused
constexpr auto   kResendEvery    = std::chrono::milliseconds(250);  // a refused slot is tried this often
const wchar_t* const kBusyLine = L"<r>The terminal is busy</>";  // the game's answer to a line it cannot take
const wchar_t* const kErrLine  = L"<r>err</>";                   // the game's answer to a line it cannot run

UE_FACT_FN(kRowEnterCommand, "sat_console_sync", L"ui_console_C", L"enterCommand", Declared);
UE_FACT_FN(kRowUbergraph, "sat_console_sync", L"ui_console_C", L"ExecuteUbergraph_ui_console", Declared);
UE_FACT_FN(kRowWriteToLog, "sat_console_sync", L"ui_console_C", L"writeToLog", Declared);
// The world's broken-device alerts: the shown terminal's own three, which its Construct binds, and the panel's.
UE_FACT_FN(kRowServerBroken, "sat_console_sync", L"ui_console_C", L"serverBroken", Declared);
UE_FACT_FN(kRowTowerBroken, "sat_console_sync", L"ui_console_C", L"radioTowerBroken", Declared);
UE_FACT_FN(kRowCoordBroken, "sat_console_sync", L"ui_console_C", L"coordDishBroken", Declared);
UE_FACT_FN(kRowServerAlert, "sat_console_sync", L"panel_SATconsole_C", L"Server Alert", Declared);
constexpr int kTagEnter = 0x53434E45;  // 'SCNE'
constexpr int kTagWrite = 0x53434E57;  // 'SCNW'
constexpr int kTagGraph = 0x53434E47;  // 'SCNG'
constexpr int kTagAlert = 0x53434E41;  // 'SCNA'

std::atomic<coop::net::Session*> g_session{nullptr};
bool g_watched = false;
coop::blob_chunks::Assembler g_asm;
uint32_t g_seq = 1;
Clock::time_point g_nextSweep{};
Counts g_counts{};
std::wstring g_lastConflict;  // the console whose running command last made a line wait
bool g_saidOffThread = false;

// Blobs owed to a slot whose send was refused. A blob goes whole or not at all, and one refused waits
// at the head, so a slot's blobs arrive in the order they were made. The host keeps one per client's
// slot; a client keeps slot 0's, to the host. At its cap an outbox gives up its oldest blob that is not a
// busy level, which a console needs to stop being busy.
struct Outbox {
    std::deque<std::vector<uint8_t>> q;
    Clock::time_point nextTry{};
    bool saidFull = false;
};
Outbox g_out[kMaxPeers];

// HOST: each typist's pace, by slot (0 the host's own player).
struct Typist {
    int lines = 0;
    Clock::time_point windowStart{};
    Clock::time_point nextSpawnOk{};
};
Typist g_typists[kMaxPeers];
bool g_saidRefused[kMaxPeers] = {};
bool g_saidMalformed[kMaxPeers] = {};
bool g_saidNoTerminal[kMaxPeers] = {};
bool g_saidNoContext[kMaxPeers] = {};
bool g_saidNotHeld[kMaxPeers] = {};

// HOST: the host's own lines, refused at its terminal's enterCommand and run from Tick, never inside the watch.
struct HostLine {
    int32_t dish = kNoDish;
    std::wstring name, used, line;
};
std::deque<HostLine> g_hostLines;

// HOST: the alert lines owed to the ROOT console's terminal, written from Tick.
std::deque<std::pair<std::wstring, uint8_t>> g_rootLines;
int g_alertDepth = 0;  // inside an alert's body: its write is the ROOT console's

coop::net::Session* SessionIf(coop::net::Role role) {
    auto* s = g_session.load(std::memory_order_acquire);
    return (s && s->running() && s->role() == role) ? s : nullptr;
}

// ---- the wire ----

void Flush(uint8_t slot) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;
    Outbox& o = g_out[slot];
    while (!o.q.empty()) {
        if (!coop::blob_chunks::SendBlobToSlot(s, slot, ReliableKind::SatConsole, g_seq++, o.q.front())) {
            o.nextTry = Clock::now() + kResendEvery;
            return;
        }
        o.q.pop_front();
    }
    o.saidFull = false;
}

void Enqueue(uint8_t slot, std::vector<uint8_t> blob) {
    Outbox& o = g_out[slot];
    if (o.q.size() >= kOutboxCap) {
        for (auto it = o.q.begin(); it != o.q.end(); ++it) {
            if (!it->empty() && (*it)[0] != kOpBusy) {
                o.q.erase(it);
                break;
            }
        }
        if (!o.saidFull) {
            o.saidFull = true;
            UE_LOGW("sat_console: %zu blobs owed to slot %u and its sends still refused -- the oldest line dropped",
                    kOutboxCap, static_cast<unsigned>(slot));
        }
    }
    o.q.push_back(std::move(blob));
    if (Clock::now() >= o.nextTry) Flush(slot);
}

void SendLog(uint8_t slot, const std::wstring& text, uint8_t bracketsType) {
    std::vector<uint8_t> b;
    W::AppU8(b, kOpLog);
    W::AppU8(b, bracketsType);
    W::AppWStr(b, text);
    Enqueue(slot, std::move(b));
}

void SendBusy(uint8_t slot, const std::wstring& panel, bool busy) {
    std::vector<uint8_t> b;
    W::AppU8(b, kOpBusy);
    W::AppWStr(b, panel);
    W::AppU8(b, busy ? 1 : 0);
    Enqueue(slot, std::move(b));
}

void SendShow(uint8_t slot, const std::wstring& panel, const std::wstring& log) {
    std::vector<uint8_t> b;
    W::AppU8(b, kOpShow);
    W::AppWStr(b, panel);
    W::AppWStr(b, log);
    Enqueue(slot, std::move(b));
    ++g_counts.linesReturned;
}

void SendAlert(uint8_t slot, const std::wstring& text, uint8_t bracketsType) {
    std::vector<uint8_t> b;
    W::AppU8(b, kOpAlert);
    W::AppU8(b, bracketsType);
    W::AppWStr(b, text);
    Enqueue(slot, std::move(b));
}

// Whether this machine's terminal shows the ROOT console, whose lines carry the alerts already.
bool ShowsRoot() {
    void* const term = SC::LocalTerminal();
    void* const used = term ? SC::ReadUsed(term) : nullptr;
    return used && used == SC::RootPanel();
}

// Every client whose world is ready.
template <class F>
void ToReadyClients(F&& f) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected()) return;
    for (int slot = 1; slot < kMaxPeers; ++slot)
        if (s->IsSlotWorldReady(slot)) f(static_cast<uint8_t>(slot));
}

// What the host's terminals tell: a console's level and its lines, to every ready client and to this machine's screen.
void TellBusy(const std::wstring& panel, bool busy) {
    ToReadyClients([&](uint8_t slot) { SendBusy(slot, panel, busy); });
    coop::sat_console_screen::ApplyBusy(panel, busy);
}

void TellShow(const std::wstring& panel, const std::wstring& log) {
    ToReadyClients([&](uint8_t slot) { SendShow(slot, panel, log); });
    coop::sat_console_screen::ApplyShow(panel, log);
}

// A line the host will not run is answered as the game answers one it cannot take or run: its echo, then the
// reason's line, on the typist's own terminal alone. The typist already consumed it.
void AnswerRefused(uint8_t slot, const std::wstring& line, const wchar_t* why) {
    if (slot == 0) {
        ++g_counts.hostRefused;
        if (void* term = SC::LocalTerminal()) {
            SC::CallWriteToLog(term, line, 1);
            SC::CallWriteToLog(term, why, 0);
        }
        return;
    }
    SendLog(slot, line, 1);
    SendLog(slot, why, 0);
}

// ---- the typist ----

// A line whose command rests on the shared world goes to the console's terminal on the host, with the
// terminal's context as it stands: the dish its panel pointed it at (or ROOT), its name, and the panel last
// used, which names the console. A busy console answers the line itself, as it would alone; so does a line
// the terminal owns. The body is refused, which leaves its own tail unrun, so the input is consumed here as
// that tail does (ui_console.enterCommand: `command = ""`, the text box emptied); the echo and every line come
// back with the console's. The host's own player's lines go the same way, run from its Tick.
sg::Verdict OnEnterPre(const sg::Call& c) {
    const bool host = SessionIf(coop::net::Role::Host) != nullptr;
    if (!host && !SessionIf(coop::net::Role::Client)) return sg::Verdict::Run;
    void* term = c.object;
    if (term != SC::LocalTerminal()) return sg::Verdict::Run;
    bool busy = false;
    std::wstring line;
    if (!SC::ReadProcessing(term, busy) || busy || !SC::ReadEnterCommandLine(c.locals, line) ||
        T::Classify(line) != T::Runs::OnHost)
        return sg::Verdict::Run;
    std::wstring name;
    if (!SC::ReadName(term, name)) return sg::Verdict::Run;
    if (name.size() > kMaxNameChars) name.resize(kMaxNameChars);
    if (line.size() > kMaxLineChars) line.resize(kMaxLineChars);
    void* dish = SC::ReadActiveDish(term);
    const int32_t dishIdx = dish ? ue_wrap::dish::IndexOf(dish) : kNoDish;
    std::wstring used = SC::PanelName(SC::ReadUsed(term));
    if (used.size() > kMaxNameChars) used.clear();
    if (host) {
        g_hostLines.push_back(HostLine{dishIdx < 0 ? kNoDish : dishIdx, name, used, line});
    } else {
        std::vector<uint8_t> b;
        W::AppU8(b, kOpLine);
        W::AppI32(b, dishIdx < 0 ? kNoDish : dishIdx);
        W::AppWStr(b, name);
        W::AppWStr(b, used);
        W::AppWStr(b, line);
        Enqueue(0, std::move(b));
        ++g_counts.linesSent;
    }
    SC::ConsumeInput(term);
    UE_LOGI("sat_console: %s '%s' runs on the host's terminal for console '%ls' (dish %d)", host ? "HOST" : "CLIENT",
            ue_wrap::log::Text(Printable(line)).c_str(), used.c_str(), dishIdx);
    return sg::Verdict::Cancel;
}

void ClientOnBlob(const std::vector<uint8_t>& blob) {
    size_t o = 0;
    uint8_t op = 0;
    if (!W::RdU8(blob, o, op)) return;
    if (op == kOpLog) {
        uint8_t type = 0;
        std::wstring text;
        if (!W::RdU8(blob, o, type) || !W::RdWStr(blob, o, text) || text.size() > kMaxLogChars) {
            UE_LOGW("sat_console: a malformed line from the host -- dropped");
            return;
        }
        void* term = SC::LocalTerminal();
        if (!term || !SC::CallWriteToLog(term, text, type))
            UE_LOGW("sat_console: a line from the host found no terminal here -- dropped");
        return;
    }
    if (op == kOpAlert) {
        uint8_t type = 0;
        std::wstring text;
        if (!W::RdU8(blob, o, type) || !W::RdWStr(blob, o, text) || text.size() > kMaxLogChars) {
            UE_LOGW("sat_console: a malformed alert from the host -- dropped");
            return;
        }
        void* term = SC::LocalTerminal();
        if (term && !ShowsRoot()) SC::CallWriteToLog(term, text, type);
        return;
    }
    std::wstring panel;
    if (op == kOpBusy) {
        uint8_t busy = 0;
        if (!W::RdWStr(blob, o, panel) || panel.size() > kMaxNameChars || !W::RdU8(blob, o, busy)) return;
        coop::sat_console_screen::ApplyBusy(panel, busy != 0);
        return;
    }
    if (op == kOpShow) {
        std::wstring log;
        if (!W::RdWStr(blob, o, panel) || panel.size() > kMaxNameChars || !W::RdWStr(blob, o, log) ||
            log.size() > kMaxLogChars) {
            UE_LOGW("sat_console: a malformed console from the host -- dropped");
            return;
        }
        coop::sat_console_screen::ApplyShow(panel, log);
        return;
    }
    UE_LOGW("sat_console: op %u reached a client -- dropped", static_cast<unsigned>(op));
}

// ---- the host ----

void HostRunLine(uint8_t slot, int32_t dish, const std::wstring& name, const std::wstring& used,
                 const std::wstring& line) {
    Typist& ty = g_typists[slot];
    const auto now = Clock::now();
    if (now - ty.windowStart >= kWindow) {
        ty.windowStart = now;
        ty.lines = 0;
    }
    const bool spawns = T::SpawnsEveryCall(line);
    if (++ty.lines > kLinesPerWindow || (spawns && now < ty.nextSpawnOk)) {
        AnswerRefused(slot, line, kBusyLine);  // the terminal cannot take the line, as the game says it
        return;
    }
    // A muted player's line that the console does not know is answered to them alone, and the chat's gate tells
    // them so. [dev] sat_mute_off, the console drill's red: the gate is not asked.
    static const bool s_muteOff = coop::config::ResolveFlag(coop::config_registry::rows::sat_mute_off);
    auto* const s = g_session.load(std::memory_order_acquire);
    if (slot != 0 && s && !s_muteOff && !T::Known(line) && coop::moderation::mute::RefuseLine(*s, slot)) {
        AnswerRefused(slot, line, kErrLine);
        return;
    }
    // The console's panel: none is a real answer (a terminal no panel named), a name that does not resolve here is not,
    // and no terminal is made for it. A line runs only for the player who holds the console: the occupancy table's
    // claim, made when its interface was entered, is the host's word for who is at it.
    void* const panel = used.empty() ? nullptr : SC::FindPanelByName(used);
    if (!used.empty() && !panel) {
        if (!g_saidNoContext[slot]) {
            g_saidNoContext[slot] = true;
            UE_LOGW("sat_console: HOST no panel '%ls' for slot %u's line -- answered err", Printable(used).c_str(),
                    static_cast<unsigned>(slot));
        }
        AnswerRefused(slot, line, kErrLine);
        return;
    }
    // A client's line names its console: one that names none holds none, and is no way round the claim. The host's own
    // lines may name none (a terminal no panel was used at).
    if (panel || (slot != 0 && used.empty())) {
        const std::wstring key = panel ? coop::device_occupancy::SatClaimKey(panel) : std::wstring();
        if (key.empty() || coop::device_occupancy::HolderOf(key.c_str()) != slot) {
            ++g_counts.notHeld;
            if (!g_saidNotHeld[slot]) {
                g_saidNotHeld[slot] = true;
                UE_LOGW("sat_console: HOST slot %u typed '%s' at console '%ls' it does not hold -- answered err (its first; "
                        "the rest are counted)", static_cast<unsigned>(slot), ue_wrap::log::Text(Printable(line)).c_str(), used.c_str());
            }
            AnswerRefused(slot, line, kErrLine);
            return;
        }
    }
    Terminal* t = TM::TerminalFor(used);
    if (!t) {
        if (!g_saidNoTerminal[slot]) {
            g_saidNoTerminal[slot] = true;
            UE_LOGW("sat_console: HOST no terminal for console '%ls' (slot %u) -- answered err", used.c_str(),
                    static_cast<unsigned>(slot));
        }
        AnswerRefused(slot, line, kErrLine);
        return;
    }
    // A console still running a command keeps its context: its latent continuation reads the dish, name and
    // panel it started with. The game's own terminal refuses a line while busy, so does this.
    bool busy = false;
    const bool readOk = SC::ReadProcessing(t->pin.Raw(), busy);
    if (!readOk || busy) {
        AnswerRefused(slot, line, readOk ? kBusyLine : kErrLine);   // an unreadable flag is not "busy"
        return;
    }
    // A long command that writes what another console's running command writes waits for it: the host decides,
    // and the console that asked second is told which console runs it.
    for (const Terminal& o : TM::All()) {
        if (&o == t || o.running.empty() || !T::Conflicts(line, o.running)) continue;
        // By the dish of its panel, as the refusal at a taken console names it (claim_deny_gate.cpp).
        void* const its = SC::FindPanelByName(o.panel);
        void* const itsDish = its ? SC::PanelDish(its) : nullptr;
        const int32_t i = itsDish ? ue_wrap::dish::IndexOf(itsDish) : -1;
        const std::wstring who = i >= 0 ? ue_wrap::dish::TechName(i) : std::wstring(L"root");
        const std::wstring why = L"<r>Console '" + who + L"' is running " + T::CommandOf(o.running) + L"</>";
        UE_LOGI("sat_console: HOST '%s' at console '%ls' waits: console '%ls' runs '%s'", ue_wrap::log::Text(Printable(line)).c_str(),
                used.c_str(), o.panel.c_str(), ue_wrap::log::Text(Printable(o.running)).c_str());
        ++g_counts.conflicts;
        g_lastConflict = o.panel;
        AnswerRefused(slot, line, why.c_str());
        return;
    }
    // The line runs only in the context it names. One that cannot be set up is answered err and not
    // retried: a command with an effect in the world must not run twice.
    const Context ctx = TM::ApplyContext(*t, dish < kNoDish ? kNoDish : dish, name);
    if (ctx != Context::Ready) {
        if (!g_saidNoContext[slot]) {
            g_saidNoContext[slot] = true;
            UE_LOGW("sat_console: HOST no context for slot %u's line (dish %d: %s) -- answered err",
                    static_cast<unsigned>(slot), dish,
                    ctx == Context::Bad ? "past the host's dishes" : "not resolved, or the init failed");
        }
        AnswerRefused(slot, line, kErrLine);
        return;
    }
    if (!SC::WriteUsed(t->pin.Raw(), panel)) {
        if (!g_saidNoContext[slot]) {
            g_saidNoContext[slot] = true;
            UE_LOGW("sat_console: HOST the terminal took no panel '%ls' for slot %u's line -- answered err",
                    Printable(used).c_str(), static_cast<unsigned>(slot));
        }
        AnswerRefused(slot, line, kErrLine);
        return;
    }
    // A muted player's line goes to the others only when every word of it is the game's own: a command alone, or one
    // whose argument names a server or a dish of this world. sd.cal alone prints the console's name, so that name must
    // be a dish's. Any other line is answered to them alone. The lookups read the terminal's panel.
    if (slot != 0 && s && !s_muteOff) {
        std::wstring arg;
        const T::Takes takes = T::ArgumentOf(line, arg);
        bool usable = false;
        if (takes == T::Takes::Dish) usable = SC::FindsDish(t->pin.Raw(), arg.empty() ? name : arg);
        else if (arg.empty()) usable = true;
        else if (takes == T::Takes::Server) usable = SC::FindsServer(t->pin.Raw(), arg);
        if (!usable && coop::moderation::mute::RefuseLine(*s, slot)) {
            AnswerRefused(slot, line, kErrLine);
            return;
        }
    }
    if (spawns) ty.nextSpawnOk = now + kSpawnEvery;
    UE_LOGI("sat_console: HOST runs '%s' for slot %u at console '%ls' (dish %d)", ue_wrap::log::Text(Printable(line)).c_str(),
            static_cast<unsigned>(slot), used.c_str(), dish);
    if (!SC::RunCommand(t->pin.Raw(), line)) {
        AnswerRefused(slot, line, kErrLine);
        return;
    }
    t->running = line;
    t->logDirty = t->busyDirty = true;
    if (slot != 0) ++g_counts.linesRun;
    else ++g_counts.hostRan;
}

void HostOnBlob(uint8_t slot, const std::vector<uint8_t>& blob) {
    size_t o = 0;
    uint8_t op = 0;
    int32_t dish = kNoDish;
    std::wstring name, used, line;
    if (!W::RdU8(blob, o, op) || op != kOpLine || !W::RdI32(blob, o, dish) || !W::RdWStr(blob, o, name) ||
        !W::RdWStr(blob, o, used) || !W::RdWStr(blob, o, line) || name.size() > kMaxNameChars ||
        used.size() > kMaxNameChars || line.size() > kMaxLineChars) {
        if (!g_saidMalformed[slot]) {
            g_saidMalformed[slot] = true;
            UE_LOGW("sat_console: HOST a malformed blob from slot %u -- dropped", static_cast<unsigned>(slot));
        }
        return;
    }
    // The host runs only a command a typist may send: a line the table keeps on its typist's machine
    // would run on the host's own compass, player or screen. A client that sends one was not built to.
    if (T::Classify(line) != T::Runs::OnHost) {
        if (!g_saidRefused[slot]) {
            g_saidRefused[slot] = true;
            UE_LOGW("sat_console: HOST refused '%s' from slot %u -- it runs on its typist's machine",
                    ue_wrap::log::Text(Printable(line)).c_str(), static_cast<unsigned>(slot));
        }
        return;
    }
    HostRunLine(slot, dish, name, used, line);
}

// The ROOT console's terminal, in its own context, for the alerts.
Terminal* RootTerminal() {
    void* root = SC::RootPanel();
    if (!root) return nullptr;
    Terminal* t = TM::TerminalFor(SC::PanelName(root));
    if (!t) return nullptr;
    // A ROOT console made by a typist's line has its context already, and may be running that line.
    if (!t->haveContext && (TM::ApplyContext(*t, kNoDish, L"root") != Context::Ready || !SC::WriteUsed(t->pin.Raw(), root)))
        return nullptr;
    return t;
}

void DrainHostWork() {
    while (!g_hostLines.empty()) {
        HostLine l = std::move(g_hostLines.front());
        g_hostLines.pop_front();
        HostRunLine(0, l.dish, l.name, l.used, l.line);
    }
    if (!g_rootLines.empty()) {
        Terminal* t = RootTerminal();
        UE_LOGI("sat_console: HOST %zu alert line(s) onto the ROOT console%s", g_rootLines.size(),
                t ? "" : " -- no ROOT console here, dropped");
        while (!g_rootLines.empty()) {
            if (t) SC::CallWriteToLog(t->pin.Raw(), g_rootLines.front().first, g_rootLines.front().second);
            g_rootLines.pop_front();
        }
    }
}

// An alert writes into the shown terminal, whichever console it shows. The host's alert is every terminal's: it goes
// to each client, prints on the host's own terminal, and joins the ROOT console's lines from Tick. A terminal that shows
// the ROOT console gets it with those lines alone. A client's own alert is refused: the host's comes.
sg::Verdict OnWritePre(const sg::Call& c) {
    if (SessionIf(coop::net::Role::Host))
        if (Terminal* t = TM::ByObject(c.object)) {
            t->logDirty = true;  // read once the write ran, from Tick
            return sg::Verdict::Run;
        }
    if (g_alertDepth <= 0 || !c.object || c.object != SC::LocalTerminal()) return sg::Verdict::Run;
    if (SessionIf(coop::net::Role::Host)) {
        std::wstring text;
        uint8_t type = 0;
        if (!SC::ReadWriteToLogArgs(c.locals, text, type)) return sg::Verdict::Cancel;
        if (text.size() > kMaxLogChars) text.resize(kMaxLogChars);
        // [dev] alert_terminal_off, the alert drill's red: the alert is the ROOT console's alone, as before.
        static const bool s_rootOnly = coop::config::ResolveFlag(coop::config_registry::rows::alert_terminal_off);
        if (!s_rootOnly) ToReadyClients([&](uint8_t slot) { SendAlert(slot, text, type); });
        if (g_rootLines.size() < kOutboxCap) g_rootLines.emplace_back(std::move(text), type);
        return s_rootOnly || ShowsRoot() ? sg::Verdict::Cancel : sg::Verdict::Run;
    }
    return SessionIf(coop::net::Role::Client) ? sg::Verdict::Cancel : sg::Verdict::Run;
}

sg::Verdict OnAlertPre(const sg::Call&) {
    ++g_alertDepth;
    return sg::Verdict::Run;
}

void OnAlertPost(const sg::Call&) {
    if (g_alertDepth > 0) --g_alertDepth;
}

void OnBodyPost(const sg::Call& c) {
    // `scrape` zeroes the game's count without setEvent, in one pass of this ubergraph: the radios' jam reads it here, host only (a read
    // of the game's gamemode, once per console continuation).
    coop::voice::jam::OnConsoleEdge();
    if (SessionIf(coop::net::Role::Host))
        if (Terminal* t = TM::ByObject(c.object)) {
            t->busyDirty = true;
            return;
        }
    if (!SessionIf(coop::net::Role::Host) && !SessionIf(coop::net::Role::Client)) return;
    if (c.object && c.object == SC::LocalTerminal()) coop::sat_console_screen::AfterLocalBody(c.object);
}

// The three terminal watches stand or fall together: a line refused at a terminal whose console no watch would
// show would vanish. The alert watches are their own: without them an alert shows on whichever console is up.
void EnsureWatched() {
    if (g_watched) return;
    g_watched = true;
    const bool enter = sg::WatchName(kRowEnterCommand, kTagEnter, OnEnterPre, OnBodyPost);
    const bool graph = sg::WatchName(kRowUbergraph, kTagGraph, nullptr, OnBodyPost);
    const bool write = sg::WatchName(kRowWriteToLog, kTagWrite, OnWritePre, nullptr);
    if (!(enter && graph && write)) {
        if (enter) sg::UnwatchName(kRowEnterCommand, kTagEnter, OnEnterPre, OnBodyPost);
        if (graph) sg::UnwatchName(kRowUbergraph, kTagGraph, nullptr, OnBodyPost);
        if (write) sg::UnwatchName(kRowWriteToLog, kTagWrite, OnWritePre, nullptr);
        UE_LOGE("sat_console: a terminal watch did not register -- none kept, the SAT console's lines run where typed");
        return;
    }
    const bool a1 = sg::WatchName(kRowServerBroken, kTagAlert, OnAlertPre, OnAlertPost);
    const bool a2 = sg::WatchName(kRowTowerBroken, kTagAlert, OnAlertPre, OnAlertPost);
    const bool a3 = sg::WatchName(kRowCoordBroken, kTagAlert, OnAlertPre, OnAlertPost);
    const bool a4 = sg::WatchName(kRowServerAlert, kTagAlert, OnAlertPre, OnAlertPost);
    if (!(a1 && a2 && a3 && a4))
        UE_LOGW("sat_console: an alert watch did not register (server=%d tower=%d coord=%d panel=%d) -- that alert "
                "shows on whichever console is up", a1 ? 1 : 0, a2 ? 1 : 0, a3 ? 1 : 0, a4 ? 1 : 0);
}

}  // namespace

void Install(coop::net::Session* s) {
    g_session.store(s, std::memory_order_release);
    TM::SetSink(TM::Sink{TellBusy, TellShow});
    EnsureWatched();
}

void Tick() {
    if (!GT::IsGameThread()) return;
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    SC::EnsureResolved();
    const auto now = Clock::now();
    for (int i = 0; i < kMaxPeers; ++i)
        if (!g_out[i].q.empty() && now >= g_out[i].nextTry) Flush(static_cast<uint8_t>(i));
    // A terminal holds its world's desk, dish and panel: one made in a world that is known and no longer
    // the current one goes. An unknown world keeps it.
    if (void* world = WI::CurrentWorld()) {
        for (size_t i = 0; i < TM::All().size();) {
            if (!TM::All()[i].world || TM::All()[i].world == world) {
                ++i;
                continue;
            }
            UE_LOGI("sat_console: HOST a terminal discarded with its world");
            TM::DiscardAt(i);
        }
    }
    // The host runs its consoles with no one joined as well: its own lines were refused at its terminal and wait here.
    // [dev] sat_console_solo_off, the solo drill's red: only while a peer is connected, as before.
    static const bool s_soloOff = coop::config::ResolveFlag(coop::config_registry::rows::sat_console_solo_off);
    const bool host = s->role() == coop::net::Role::Host && (!s_soloOff || s->connected());
    if (host || s->connected()) {
        if (host) {
            DrainHostWork();
            TM::HostTellConsoles();
        }
        coop::sat_console_screen::FollowShown();
    }
    if (!g_asm.Idle() && now >= g_nextSweep) {
        g_nextSweep = now + std::chrono::seconds(1);
        g_asm.Sweep(now, std::chrono::seconds(10));
    }
}

void OnChunk(const coop::net::BlobChunkPayload& p, uint8_t senderSlot) {
    if (!GT::IsGameThread()) {
        if (!g_saidOffThread) {
            g_saidOffThread = true;
            UE_LOGE("sat_console: a chunk arrived off the game thread -- dropped");
        }
        return;
    }
    if (senderSlot >= kMaxPeers) return;
    std::vector<uint8_t> blob;
    if (!g_asm.OnChunk(p, senderSlot, blob)) return;
    if (SessionIf(coop::net::Role::Host)) {
        if (senderSlot != 0) HostOnBlob(senderSlot, blob);
    } else if (SessionIf(coop::net::Role::Client)) {
        if (senderSlot == 0) ClientOnBlob(blob);
    }
}

void OnPeerWorldReady(int slot) {
    if (!SessionIf(coop::net::Role::Host) || slot < 1 || slot >= kMaxPeers) return;
    // Every console's lines and level, so a joiner's consoles show what they ran before it came.
    for (Terminal& t : TM::All()) {
        SendShow(static_cast<uint8_t>(slot), t.panel, t.logSent);
        SendBusy(static_cast<uint8_t>(slot), t.panel, t.busySent);
        ++g_counts.rebinds;
        if (t.busySent) ++g_counts.busyRebinds;
    }
    if (!TM::All().empty())
        UE_LOGI("sat_console: HOST slot %d's world is ready -- %zu console(s) sent to it", slot, TM::All().size());
}

void OnPeerGone(uint8_t slot) {
    if (slot >= kMaxPeers) return;
    g_asm.ClearSlot(slot);
    g_out[slot] = Outbox{};
    g_typists[slot] = Typist{};
    g_saidRefused[slot] = g_saidMalformed[slot] = g_saidNoTerminal[slot] = g_saidNoContext[slot] = g_saidNotHeld[slot] = false;
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    // A host whose last client left lives on: its consoles and what they run, their lines, its own waiting lines, its
    // screen and its counts stay. What a client's presence held went with OnPeerGone, which this edge's departures run
    // first, slot by slot.
    // [dev] sat_console_last_leave_off, the rejoin drill's red: the last leave takes everything, as the session's end does.
    static const bool s_keepOff = coop::config::ResolveFlag(coop::config_registry::rows::sat_console_last_leave_off);
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft && !s_keepOff) return;
    coop::sat_console_screen::ReleaseLocal();
    g_hostLines.clear();
    g_rootLines.clear();
    g_alertDepth = 0;
    TM::DiscardAll();
    coop::sat_console_screen::Clear();
    TM::ForgetHistory();
    for (auto& o : g_out) o = Outbox{};
    for (auto& t : g_typists) t = Typist{};
    for (bool& b : g_saidRefused) b = false;
    for (bool& b : g_saidMalformed) b = false;
    for (bool& b : g_saidNoTerminal) b = false;
    for (bool& b : g_saidNoContext) b = false;
    for (bool& b : g_saidNotHeld) b = false;
    g_asm.Clear();
    if (g_counts.linesSent || g_counts.linesRun)
        UE_LOGI("sat_console: session end -- %llu line(s) sent to the host, %llu run for clients",
                static_cast<unsigned long long>(g_counts.linesSent),
                static_cast<unsigned long long>(g_counts.linesRun));
    g_counts = Counts{};
    g_lastConflict.clear();
}

std::wstring LastConflictPanel() {
    return g_lastConflict;
}

Counts LaneCounts() {
    return g_counts;
}

}  // namespace coop::sat_console_sync
