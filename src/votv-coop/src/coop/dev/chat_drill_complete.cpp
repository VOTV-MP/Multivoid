// coop/dev/chat_drill_complete.cpp -- see coop/dev/chat_drill_complete.h.

#include "coop/dev/chat_drill_complete.h"

#include "coop/commands/command_sync.h"
#include "coop/dev/command_drill.h"
#include "coop/dev/game_window.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/core/log.h"
#include "ui/chat_input.h"
#include "ui/imgui_overlay.h"

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace coop::dev::chat_drill_complete {
namespace {

namespace CS = coop::command_sync;
namespace GW = coop::dev::game_window;

// The stages, each typed into an empty field and then pressed Tab `tabs` times, and then, when `pick` is
// set, a candidate picked as a click picks it. What the field must read after each step is not written
// here: it is what CompleteCommandLine, the function the selftest holds, returns for the typed text
// (Expected below). Stage one's text is a two-letter prefix that gives THIS peer two or more candidates,
// so its Tabs cycle in place and the pick replaces what the cycle inserted; stage two's is the shortest
// prefix of `help` that gives one, so its Tab inserts it with a space. Both are found in ChooseStages,
// since a client sees fewer roots than the host.
struct Stage {
    std::string typed;
    int tabs;
    bool pick;
};
Stage g_stages[2] = {{"", 2, true}, {"", 1, false}};
constexpr std::string_view kHelpHeader = "Commands you can use:";

constexpr unsigned kBudgetS = 90;           // a phase that waits on the world or the host
// A step that waits only on the bar answering a key this drill posted: a few frames on a healthy peer, so a
// longer silence is a key the bar never took, and the peer says so rather than waiting out the run.
constexpr unsigned kStepBudgetS = 20;

enum class Phase : uint8_t { Ready, OpenBar, WaitField, Type, AfterTab, AfterPick, Clear, WaitReply, Done };

Phase g_phase = Phase::Ready;
bool g_isHost = false;
char g_role[16] = "host";
uint64_t g_phaseStartMs = 0;
bool g_opened = false;     // the drill has opened the bar
const char* g_what = "";
unsigned g_budgetS = kBudgetS;
size_t g_stage = 0;        // the index into g_stages
size_t g_posted = 0;       // characters of the stage's text posted so far
int g_tabsPosted = 0;      // Tabs posted in this stage
unsigned g_tabsBefore = 0;   // the bar's handled-Tab count when the last Tab was posted
unsigned g_appliedBefore = 0;  // its inserted-candidate count when the pick was requested
bool g_backPending = false;  // a Backspace is posted and the field has not yet shrunk
size_t g_backWant = 0;

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void Enter(Phase p, const char* what) {
    g_phase = p;
    g_phaseStartMs = NowMs();
    g_what = what;
    const bool step = p == Phase::Type || p == Phase::AfterTab || p == Phase::AfterPick || p == Phase::Clear;
    g_budgetS = step ? kStepBudgetS : kBudgetS;
}

bool BudgetOut(uint64_t now) { return now - g_phaseStartMs >= static_cast<uint64_t>(g_budgetS) * 1000; }

// Every exit path ends here: the reply observer is cleared and a bar still open is closed.
void Finish() {
    CS::SetReplyObserver(nullptr);
    if (ui::chat_input::IsOpen()) ui::chat_input::Close();
    g_phase = Phase::Done;
}

void Pass() {
    UE_LOGI("[CHAT-DRILL] %s PASS", g_role);
    ue_wrap::log::Flush();
    Finish();
}

void Fail(const char* why) {
    UE_LOGW("[CHAT-DRILL] %s FAIL: %s", g_role, why);
    Finish();
}

// A wait that never got its event ends here as INVALID, not a verdict: what it waited for, how long, and
// what the bar showed, so a stall names itself.
void Abort() {
    const ui::chat_input::DrillView v = ui::chat_input::ReadForDrill();
    UE_LOGW("[CHAT-DRILL] %s ABORT: INVALID, %s not reached in %u s (stage %zu, field %s, text '%s', "
            "tabs handled %u, inserts %u)",
            g_role, g_what, g_budgetS, g_stage, v.fieldActive ? "active" : "inactive", v.line, v.tabsHandled,
            v.applied);
    Finish();
}

void AbortWhy(const std::string& why) {
    UE_LOGW("[CHAT-DRILL] %s ABORT: %s", g_role, why.c_str());
    Finish();
}

// The operator state the bar completes with (chat_input.cpp RefreshCompletion).
bool OperatorNow() {
    coop::roster::Snapshot rs;
    coop::roster::GetSnapshot(rs);
    return coop::roster::LocalIsHost() || !rs.inSession;
}

coop::commands::CompletionResult CompleteFor(const coop::commands::CompletionCatalog& cat,
                                             std::string_view after, bool isOp) {
    return coop::commands::CompleteCommandLine(cat, after, isOp, std::vector<coop::commands::PlayerHint>());
}

// Picks the two stages' texts from the pure function over this peer's catalog and role. False with the
// reason set when the catalog is not built yet (try again) or `*unmeasured` when no prefix fits.
bool ChooseStages(std::string& why, bool* unmeasured) {
    *unmeasured = false;
    const auto catalog = CS::CompletionSnapshot();
    if (!catalog) { why = "the command catalog is not built"; return false; }
    const bool isOp = OperatorNow();
    g_stages[0].typed.clear();
    g_stages[1].typed.clear();
    // Stage one: the first two-letter run of a root or alias name that gives two or more candidates.
    for (const auto& root : catalog->roots) {
        std::vector<std::string> names{root.name};
        for (const auto& a : root.aliases) names.push_back(a.name);
        for (const std::string& name : names) {
            for (size_t i = 0; i + 2 <= name.size() && g_stages[0].typed.empty(); ++i) {
                if (CompleteFor(*catalog, std::string_view(name).substr(i, 2), isOp).candidates.size() >= 2)
                    g_stages[0].typed = "/" + name.substr(i, 2);
            }
        }
        if (!g_stages[0].typed.empty()) break;
    }
    // Stage two: the shortest prefix of `help` that is one candidate, `help` itself.
    const std::string_view help = "help";
    for (size_t len = 2; len <= help.size() && g_stages[1].typed.empty(); ++len) {
        const coop::commands::CompletionResult r = CompleteFor(*catalog, help.substr(0, len), isOp);
        if (r.candidates.size() == 1 && r.candidates[0].insertText == help)
            g_stages[1].typed = "/" + std::string(help.substr(0, len));
    }
    if (g_stages[0].typed.empty() || g_stages[1].typed.empty()) {
        why = std::string("no ") + (g_stages[0].typed.empty() ? "two-letter prefix with two candidates" :
                                                                  "single-match prefix of help") +
              " exists for role " + g_role;
        *unmeasured = true;
        return false;
    }
    return true;
}

// What the field must read after Tab number `tabNo` (from 0) of `stage`, or after the pick of candidate 0
// (`pick`), from the pure completion over the real catalog and the roster's operator state: the candidate
// that Tab number picks in the cycle, with its space only when it is the single candidate; a pick always
// takes the candidate's own space. False with `why` set when it cannot be said, which the drill reports as
// ABORT: the catalog is not built, or the registry no longer gives the stage the candidates it exists for.
bool Expected(size_t stage, int tabNo, bool pick, std::string& out, std::string& why) {
    const auto catalog = CS::CompletionSnapshot();
    if (!catalog) { why = "the command catalog is not built"; return false; }
    const bool isOp = OperatorNow();
    const std::string_view after = std::string_view(g_stages[stage].typed).substr(1);
    const coop::commands::CompletionResult r = CompleteFor(*catalog, after, isOp);
    const size_t n = r.candidates.size();
    if (n == 0 || (g_stages[stage].tabs > 1 && n < 2)) {
        why = "the registry gives '" + g_stages[stage].typed + "' " + std::to_string(n) +
              " candidates for role " + g_role + ", not enough for its stage";
        return false;
    }
    const auto& cand = r.candidates[pick ? 0 : static_cast<size_t>(tabNo) % n];
    out = "/" + std::string(after.substr(0, r.replaceFrom)) + cand.insertText;
    if (pick ? cand.appendSpace : (n == 1 && cand.appendSpace)) out.push_back(' ');
    return true;
}

// The stage is done: the next begins on an emptied field, or the line is submitted.
void FinishStage() {
    if (g_stage + 1 < std::size(g_stages)) {
        ++g_stage;
        g_posted = 0;
        g_backPending = false;
        Enter(Phase::Clear, "the field cleared");
        return;
    }
    GW::PostKeyPress(VK_RETURN);
    Enter(Phase::WaitReply, "the command's first reply");
}

// The first reply line the command run answers with: /help's header, or the drill has failed.
void Observe(std::string_view line) {
    if (g_phase != Phase::WaitReply) return;
    if (line == kHelpHeader) { Pass(); return; }
    char why[160];
    std::snprintf(why, sizeof(why), "the reply was '%.*s'", static_cast<int>(line.size()), line.data());
    Fail(why);
}

}  // namespace

void Tick(coop::net::Session* session) {
    const uint64_t now = NowMs();
    switch (g_phase) {
    case Phase::Ready: {
        g_isHost = session->role() == coop::net::Role::Host;
        // A host types once its world has settled and its first client's world is up: every window of the
        // run exists by then, so none takes the foreground while the bar is open (a window that loses
        // focus with a surface open has the keys of that frame dropped by ImGui).
        if (g_isHost ? !(coop::host_world_settle::Settled() && session->IsSlotWorldReady(1))
                     : !coop::dev::command_drill::ClientReady(session))
            return;
        if (g_isHost) {
            std::snprintf(g_role, sizeof(g_role), "host");
        } else {
            std::snprintf(g_role, sizeof(g_role), "c%u",
                          static_cast<unsigned>(coop::players::Registry::Get().LocalPeerId()));
        }
        g_stage = 0;
        g_posted = 0;
        CS::SetReplyObserver(&Observe);
        g_opened = false;
        Enter(Phase::OpenBar, "the chat bar open");
        return;
    }
    case Phase::OpenBar: {
        if (ui::chat_input::IsOpen()) {
            Enter(Phase::WaitField, "the field holding the keyboard");
            return;
        }
        // The bar is opened through the function the T hotkey calls, once every gate that hotkey asks
        // holds but one: the foreground window. A rig runs its peers in background windows and the drill
        // must not take the keyboard from whoever is using the machine, so that one gate is
        // bypassed and said so; the arm is about completion, not about T. Everything typed after this goes
        // through the window procedure as keys and characters do. A budget that runs out names the gate.
        const std::string blocker = ui::imgui_overlay::ChatOpenBlocker(/*ignoreForeground=*/true);
        if (BudgetOut(now)) {
            AbortWhy(blocker.empty() ? std::string("chat_input::Open was called and the bar stayed shut")
                                     : "the chat bar cannot open: " + blocker);
            return;
        }
        if (blocker.empty() && !g_opened) {
            g_opened = true;
            UE_LOGI("[CHAT-DRILL] %s opens the chat bar directly: the foreground-window gate is bypassed for the "
                    "drill (every other gate of the T hotkey holds)", g_role);
            ui::chat_input::Open();
        }
        return;
    }
    case Phase::WaitField: {
        if (!ui::chat_input::ReadForDrill().fieldActive) {
            if (BudgetOut(now)) Abort();
            return;
        }
        std::string why;
        bool unmeasured = false;
        if (!ChooseStages(why, &unmeasured)) {
            if (unmeasured) AbortWhy(why);
            else if (BudgetOut(now)) Abort();
            return;
        }
        UE_LOGI("[CHAT-DRILL] %s stages: cycle '%s', single '%s'", g_role, g_stages[0].typed.c_str(),
                g_stages[1].typed.c_str());
        Enter(Phase::Type, "the typed line in the field");
        return;
    }
    case Phase::Type: {
        // One character at a time: the next is posted once the field shows the last, so a character
        // is never typed into a field that has not taken the one before it.
        const ui::chat_input::DrillView v = ui::chat_input::ReadForDrill();
        const std::string_view line(v.line);  // the bar keeps its text NUL-terminated
        const std::string_view typed = g_stages[g_stage].typed;
        if (line.size() >= g_posted && line != typed.substr(0, g_posted)) {
            std::string why = "the field read '" + std::string(line) + "' while typing";
            Fail(why.c_str());
            return;
        }
        if (line.size() < g_posted) {
            if (BudgetOut(now)) Abort();
            return;
        }
        if (g_posted < typed.size()) {
            GW::PostChar(static_cast<wchar_t>(typed[g_posted]));
            ++g_posted;
            return;
        }
        g_tabsBefore = v.tabsHandled;
        GW::PostKeyPress(VK_TAB);
        g_tabsPosted = 1;
        Enter(Phase::AfterTab, "the bar to handle Tab");
        return;
    }
    case Phase::AfterTab: {
        const ui::chat_input::DrillView v = ui::chat_input::ReadForDrill();
        // The verdict waits for the event: the bar has handled this Tab (its callback ran and the frame
        // that ran it has published the field), whatever the callback then did to the text.
        if (v.tabsHandled <= g_tabsBefore) {
            if (BudgetOut(now)) Abort();
            return;
        }
        const std::string_view line(v.line);  // the bar keeps its text NUL-terminated
        std::string want, why;
        if (!Expected(g_stage, g_tabsPosted - 1, false, want, why)) { AbortWhy(why); return; }
        if (line != want) {
            why = "Tab " + std::to_string(g_tabsPosted) + " left the field as '" + std::string(line) +
                  "', expected '" + want + "'";
            Fail(why.c_str());
            return;
        }
        if (g_tabsPosted < g_stages[g_stage].tabs) {
            g_tabsBefore = v.tabsHandled;
            GW::PostKeyPress(VK_TAB);
            ++g_tabsPosted;
            Enter(Phase::AfterTab, "the bar to handle the next Tab");
            return;
        }
        if (g_stages[g_stage].pick) {
            // Another candidate through the function a click on it calls, over the Tab cycle: the field
            // must then hold that candidate in place of the one the cycle inserted.
            g_appliedBefore = v.applied;
            ui::chat_input::PickForDrill(0);
            Enter(Phase::AfterPick, "the pick applied");
            return;
        }
        FinishStage();
        return;
    }
    case Phase::AfterPick: {
        const ui::chat_input::DrillView v = ui::chat_input::ReadForDrill();
        if (v.applied <= g_appliedBefore) {
            if (BudgetOut(now)) Abort();
            return;
        }
        std::string want, why;
        if (!Expected(g_stage, 0, true, want, why)) { AbortWhy(why); return; }
        const std::string_view line(v.line);
        if (line != want) {
            why = "the pick left the field as '" + std::string(line) + "', expected '" + want + "'";
            Fail(why.c_str());
            return;
        }
        FinishStage();
        return;
    }
    case Phase::Clear: {
        // One Backspace at a time, the next once the field has shrunk, until it is empty.
        const std::string_view line(ui::chat_input::ReadForDrill().line);
        if (line.empty()) { Enter(Phase::Type, "the typed line in the field"); return; }
        if (g_backPending && line.size() > g_backWant) {
            if (BudgetOut(now)) Abort();
            return;
        }
        g_backWant = line.size() - 1;
        g_backPending = true;
        GW::PostKeyPress(VK_BACK);
        return;
    }
    case Phase::WaitReply:
        if (BudgetOut(now)) Abort();
        return;
    case Phase::Done:
        return;
    }
}

void OnDisconnect() {
    CS::SetReplyObserver(nullptr);
    if (g_phase != Phase::Ready && g_phase != Phase::Done && ui::chat_input::IsOpen())
        ui::chat_input::Close();
    g_phase = Phase::Ready;
    g_stage = 0;
    g_posted = 0;
    g_tabsPosted = 0;
}

}  // namespace coop::dev::chat_drill_complete
