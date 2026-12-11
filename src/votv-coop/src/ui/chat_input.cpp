// ui/chat_input.cpp -- see ui/chat_input.h.

#include "ui/chat_input.h"

#include "l10n/l10n.h"

#include "coop/commands/command_complete.h"
#include "coop/commands/command_sync.h"
#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/roster.h"
#include "ui/chat_emoji_picker.h"
#include "ui/chat_emoji_popup.h"
#include "ui/chat_emotes.h"
#include "ui/fonts.h"
#include "ui/scale.h"

#include "imgui.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace ui::chat_input {
namespace {

std::atomic<bool> g_open{false};
char g_buf[204] = {};          // render-thread only (matches ChatMessagePayload.text + NUL)
static_assert(sizeof(g_buf) == sizeof(DrillView::line), "the drill's view carries the whole line");
bool g_focusPending = false;   // focus the field on the first frame after Open

// Up/Down send-history recall, the chat-imgui-samp shape: the last
// kHistoryMax sent lines, newest LAST. g_histPos = -1 means "live" (not browsing);
// entering history stashes the live text so Down past the newest restores it.
// Render thread only (the InputText callback + Render run there).
constexpr size_t kHistoryMax = 16;
std::deque<std::string> g_history;
int g_histPos = -1;
std::string g_liveStash;

// Command completion, render thread only: Open and Close come from other threads, so they never touch
// it; they raise g_resetPending and the next frame's Render clears it. g_comp is the result for the text up to the cursor
// as of the last edit or cursor move; it is recomputed only when that text or the cursor
// changes (the latch below), never per frame. g_selIdx is the highlighted candidate.
int g_cursorByte = 0;
int g_selIdx = 0;
coop::commands::CompletionResult g_comp;
std::string g_lastCompText;
int g_lastCompCursor = -1;

std::atomic<bool> g_resetPending{false};

// A candidate chosen by a click or by Tab is applied inside the InputText callback of the
// next frame, the only place the field's buffer may be edited (ImGui owns it while active).
bool g_applyPending = false;
size_t g_applyFrom = 0;
size_t g_applyLen = 0;
std::string g_applyText;

// Tab cycling: the first Tab freezes the candidate list and the span it replaces, so each
// further Tab swaps the previous candidate for the next one instead of completing again.
bool g_cycling = false;
size_t g_cycleAnchor = 0;
size_t g_cycleLen = 0;
coop::commands::CompletionResult g_cycleComp;

// What the drill reads of the bar: written by the render thread each frame, read by the game
// thread, so both sit behind one lock. Kept only while the drill that reads it runs. The two counters
// are the render thread's own; a frame publishes them together with the line they produced.
std::mutex g_viewMu;
DrillView g_view;
unsigned g_tabsHandled = 0;
unsigned g_applied = 0;
std::atomic<int> g_pickRequest{-1};  // a candidate the drill asks to be picked as a click picks it

bool DrillRuns() {
    static const bool v = coop::config::ResolveEnum(::coop::config_registry::rows::chat_drill) == "complete";
    return v;
}

// Dev red (chat_complete_break): completion finds nothing, so Tab has nothing to insert.
bool BreakCompletion() {
    static const bool v =
        coop::config::ResolveFlag(::coop::config_registry::rows::chat_complete_break);
    return v;
}

// The command popup's state back to nothing: no candidates, no Tab cycle.
void ClearCommandState() {
    g_selIdx = 0;
    g_comp = {};
    g_lastCompText.clear();
    g_lastCompCursor = -1;
    g_cycling = false;
}

void ResetCompletion() {
    ClearCommandState();
    ui::chat_emoji_popup::Reset();
    g_applyPending = false;
}

// What Open and Close ask for: the completion state, the emoji picker and the cursor back to a fresh bar.
void ResetBar() {
    ResetCompletion();
    ui::chat_emoji_picker::Close();
    g_cursorByte = 0;
}

// An edit an emoji popup or the picker asks for, applied like a command candidate: in the next
// frame's InputText callback.
void QueueEdit(const ui::chat_input::Insert& e) {
    g_cycling = false;
    g_applyFrom = e.from;
    g_applyLen = e.len;
    g_applyText = e.text;
    g_applyPending = true;
    g_focusPending = true;
}

void QueueInsert(const coop::commands::CompletionResult& comp, int idx, bool isTabCycle) {
    if (idx < 0 || idx >= static_cast<int>(comp.candidates.size())) return;
    const auto& cand = comp.candidates[static_cast<size_t>(idx)];
    const bool single = (comp.candidates.size() == 1);
    std::string text = cand.insertText;
    if (cand.appendSpace && (!isTabCycle || single)) text.push_back(' ');

    if (isTabCycle && !single) {
        if (!g_cycling) {
            g_cycleComp = comp;
            g_cycleAnchor = 1 + comp.replaceFrom;
            g_cycleLen = comp.replaceLen;
            g_cycling = true;
        }
        g_applyFrom = g_cycleAnchor;
        g_applyLen = g_cycleLen;
    } else {
        // A pick while a Tab cycle is under way replaces what the cycle inserted, not the partial
        // token the cycle began with.
        g_applyFrom = g_cycling ? g_cycleAnchor : 1 + comp.replaceFrom;
        g_applyLen = g_cycling ? g_cycleLen : comp.replaceLen;
        g_cycling = false;
    }
    g_applyText = std::move(text);
    g_applyPending = true;
    g_focusPending = true;
}

// Called every frame the field shows a command, and from the edit and cursor callbacks. The
// text up to the cursor and the cursor are compared as views, so a frame where neither moved
// allocates nothing and runs no completion; the roster and the catalog are read only on a
// change. The command set is fixed once the registry is built (command_sync.cpp, Commands()), so
// the catalog never needs a refresh; the player list is as of the last keystroke.
void RefreshCompletion(const char* buf, int cursorPos) {
    if (buf[0] != '/') {
        ClearCommandState();
        ui::chat_emoji_popup::Refresh(buf, cursorPos);
        return;
    }
    ui::chat_emoji_popup::Reset();
    const int clampedCursor = std::clamp(cursorPos, 1, static_cast<int>(std::strlen(buf)));
    const std::string_view afterSlash(buf + 1, static_cast<size_t>(clampedCursor - 1));
    if (clampedCursor == g_lastCompCursor && afterSlash == g_lastCompText) return;

    // No catalog yet (the game thread has not built it): nothing is latched, so the next frame
    // asks again and the popup fills as soon as the snapshot lands.
    const auto catalog = coop::command_sync::CompletionSnapshot();
    if (!catalog) {
        g_comp = {};
        g_lastCompCursor = -1;
        return;
    }
    g_lastCompText.assign(afterSlash);
    g_lastCompCursor = clampedCursor;
    g_selIdx = 0;
    if (BreakCompletion()) {
        g_comp = {};
        return;
    }

    coop::roster::Snapshot rs;
    coop::roster::GetSnapshot(rs);
    std::vector<coop::commands::PlayerHint> players;
    players.reserve(static_cast<size_t>(std::max(0, rs.count)));
    for (int i = 0; i < rs.count; ++i) {
        if (!rs.rows[i].connected) continue;
        players.push_back(coop::commands::PlayerHint{rs.rows[i].nick, rs.rows[i].playerNo});
    }
    const bool isOp = coop::roster::LocalIsHost() || !rs.inSession;
    g_comp = coop::commands::CompleteCommandLine(*catalog, afterSlash, isOp, players);
}

void ApplyPendingTo(ImGuiInputTextCallbackData* data) {
    if (!g_applyPending) return;
    g_applyPending = false;
    const int from = std::clamp(static_cast<int>(g_applyFrom), 0, data->BufTextLen);
    const int delLen = std::clamp(static_cast<int>(g_applyLen), 0, data->BufTextLen - from);
    data->DeleteChars(from, delLen);
    const int lenBefore = data->BufTextLen;
    data->InsertChars(from, g_applyText.c_str());
    // The buffer is fixed-size and may cut the insert, so the cycle keeps what actually went in.
    if (g_cycling) g_cycleLen = static_cast<size_t>(data->BufTextLen - lenBefore);
    ++g_applied;
    data->SelectionStart = data->SelectionEnd = data->CursorPos;
    g_cursorByte = data->CursorPos;
    if (!g_cycling) RefreshCompletion(data->Buf, data->CursorPos);
}

int InputCallback(ImGuiInputTextCallbackData* data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackAlways) {
        g_cursorByte = data->CursorPos;
        ApplyPendingTo(data);
        return 0;
    }

    if (data->EventFlag == ImGuiInputTextFlags_CallbackEdit) {
        g_cycling = false;
        g_histPos = -1;
        g_cursorByte = data->CursorPos;
        RefreshCompletion(data->Buf, data->CursorPos);
        return 0;
    }

    if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
        ++g_tabsHandled;
        if (data->Buf[0] != '/') {
            // Tab on a line that is not a command takes the highlighted emoji, when the popup shows any.
            RefreshCompletion(data->Buf, data->CursorPos);
            if (const auto edit = ui::chat_emoji_popup::Accept()) {
                QueueEdit(*edit);
                ApplyPendingTo(data);
            }
            return 0;
        }
        if (!g_cycling) RefreshCompletion(data->Buf, data->CursorPos);
        const auto& src = g_cycling ? g_cycleComp : g_comp;
        if (src.candidates.empty()) return 0;
        if (g_cycling) g_selIdx = (g_selIdx + 1) % static_cast<int>(src.candidates.size());
        QueueInsert(src, g_selIdx, true);
        ApplyPendingTo(data);
        return 0;
    }

    if (data->EventFlag != ImGuiInputTextFlags_CallbackHistory) return 0;

    // Up/Down move the popup's highlight while it shows candidates; history takes them otherwise.
    if (g_histPos < 0 && data->Buf[0] == '/' && !g_comp.candidates.empty()) {
        const int n = static_cast<int>(g_comp.candidates.size());
        if (data->EventKey == ImGuiKey_UpArrow) g_selIdx = (g_selIdx - 1 + n) % n;
        else if (data->EventKey == ImGuiKey_DownArrow) g_selIdx = (g_selIdx + 1) % n;
        g_cycling = false;
        return 0;
    }
    if (g_histPos < 0 && data->Buf[0] != '/' && ui::chat_emoji_popup::Visible()) {
        if (data->EventKey == ImGuiKey_UpArrow) ui::chat_emoji_popup::Move(-1);
        else if (data->EventKey == ImGuiKey_DownArrow) ui::chat_emoji_popup::Move(1);
        return 0;
    }

    if (g_history.empty()) return 0;
    const int last = static_cast<int>(g_history.size()) - 1;
    if (data->EventKey == ImGuiKey_UpArrow) {
        if (g_histPos < 0) { g_liveStash = data->Buf; g_histPos = last; }
        else if (g_histPos > 0) --g_histPos;
    } else if (data->EventKey == ImGuiKey_DownArrow) {
        if (g_histPos < 0) return 0;      // already live
        if (g_histPos < last) ++g_histPos;
        else {                             // past the newest -> restore the stash
            data->DeleteChars(0, data->BufTextLen);
            data->InsertChars(0, g_liveStash.c_str());
            g_histPos = -1;
            g_cycling = false;
            RefreshCompletion(data->Buf, data->CursorPos);
            return 0;
        }
    } else {
        return 0;
    }
    data->DeleteChars(0, data->BufTextLen);
    data->InsertChars(0, g_history[static_cast<size_t>(g_histPos)].c_str());
    g_cycling = false;
    RefreshCompletion(data->Buf, data->CursorPos);
    return 0;
}

// A click on candidate `i` of the list the popup shows, and the drill's request for the same.
void PickCandidate(const coop::commands::CompletionResult& comp, int i) {
    g_selIdx = i;
    QueueInsert(comp, i, false);
}

// The candidate list under the field. A candidate's hint is a msgid when the completion engine
// marked it (selector and duration words) and the registry's English otherwise, so one lookup
// translates what has a translation and leaves the rest as it is.
void DrawCompletionPopup(float x, float y, float colW) {
    if (g_buf[0] != '/') return;
    const auto& viewComp = g_cycling ? g_cycleComp : g_comp;
    if (viewComp.candidates.empty() && viewComp.usageLine.empty()) return;

    using ui::scale::S;
    ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(colW, 0.f), ImVec2(colW, S(240.f)));
    ImGui::SetNextWindowBgAlpha(0.82f);
    const ImGuiWindowFlags pflags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    if (ImGui::Begin("##coop_chat_complete", nullptr, pflags)) {
        if (!viewComp.usageLine.empty()) {
            ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.f, 1.f), "%s", viewComp.usageLine.c_str());
            if (!viewComp.usageDesc.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("- %s", l10n::T(viewComp.usageDesc.c_str()));
            }
            if (!viewComp.candidates.empty()) ImGui::Separator();
        }
        constexpr int kMaxShown = 8;
        const int total = static_cast<int>(viewComp.candidates.size());
        const int start = (g_selIdx >= kMaxShown) ? (g_selIdx - kMaxShown + 1) : 0;
        const int end = std::min(total, start + kMaxShown);
        for (int i = start; i < end; ++i) {
            const auto& c = viewComp.candidates[static_cast<size_t>(i)];
            const bool selected = (i == g_selIdx);
            ImGui::PushID(i);
            if (ImGui::Selectable(c.displayText.c_str(), selected, ImGuiSelectableFlags_AllowOverlap))
                PickCandidate(viewComp, i);
            if (!c.hint.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("  %s", l10n::T(c.hint.c_str()));
            }
            ImGui::PopID();
        }
        if (total > kMaxShown) {
            char more[64];
            l10n::Fmt(more, sizeof(more), l10n::T("  ... (%1$d/%2$d)"), g_selIdx + 1, total);
            ImGui::TextDisabled("%s", more);
        }
        if (!viewComp.candidates.empty())
            ImGui::TextDisabled("%s", l10n::T("Tab = complete, Up/Down = choose, click = pick"));
    }
    ImGui::End();
}

// The frame's account for the drill: whether the field holds the keyboard, the Tabs and inserts handled
// so far, and the text as it now stands.
void PublishView(bool fieldActive) {
    if (!DrillRuns()) return;
    std::lock_guard<std::mutex> lk(g_viewMu);
    g_view.fieldActive = fieldActive;
    g_view.tabsHandled = g_tabsHandled;
    g_view.applied = g_applied;
    std::memcpy(g_view.line, g_buf, sizeof(g_view.line));
}

}  // namespace

bool IsOpen() { return g_open.load(std::memory_order_relaxed); }

DrillView ReadForDrill() {
    std::lock_guard<std::mutex> lk(g_viewMu);
    return g_view;
}

void PickForDrill(int index) { g_pickRequest.store(index, std::memory_order_release); }

// Open/Close are reached from THREE threads -- the WndProc T and ESC edges, the
// render-thread Enter-submit, and the render-thread SEH unlatch -- so the store is
// told through SetChatOpen, which writes atomics only and never the line deques.
// That flag is what suspends the TTL clock (a reader must not watch the history
// expire under them) and what makes the store publish the retained tier at all.
void Open() {
    g_buf[0] = '\0';
    g_focusPending = true;
    g_histPos = -1;
    g_resetPending.store(true, std::memory_order_release);
    // Asks the game thread for the command catalog now, so it is there by the first `/`.
    (void)coop::command_sync::CompletionSnapshot();
    g_open.store(true, std::memory_order_relaxed);
    coop::chat_feed::SetChatOpen(true);
}

void Close() {
    g_open.store(false, std::memory_order_relaxed);
    g_buf[0] = '\0';
    g_histPos = -1;
    g_resetPending.store(true, std::memory_order_release);
    if (DrillRuns()) {
        std::lock_guard<std::mutex> lk(g_viewMu);
        g_view.fieldActive = false;
        g_view.line[0] = '\0';
    }
    coop::chat_feed::SetChatOpen(false);
}

void Render() {
    if (!IsOpen()) return;
    // ESC -> close WITHOUT sending. The WndProc also closes on ESC before the
    // capture-swallow (so the game pause menu opens normally); this in-frame
    // check is the belt-and-braces for paths where the keydown reached ImGui.
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { Close(); return; }
    if (g_resetPending.exchange(false, std::memory_order_acq_rel)) ResetBar();
    const int pick = g_pickRequest.exchange(-1, std::memory_order_acq_rel);
    if (pick >= 0) PickCandidate(g_cycling ? g_cycleComp : g_comp, pick);

    ui::chat_emotes::EnsureLoaded();

    ImFont* chatFont = ui::fonts::FontFor(ui::fonts::Role::Chat);
    if (chatFont) ImGui::PushFont(chatFont);

    const ImGuiIO& io = ImGui::GetIO();
    using ui::scale::S;
    const float pad = S(14.f);
    // Sit just under the chat feed (the feed's bottom edge is at 0.5 of the
    // screen height -- ui/hud.cpp DrawChat kBottomFrac).
    const float inputY = io.DisplaySize.y * 0.5f + S(6.f);
    // The chat COLUMN owns one width: the input bar matches the feed's word-wrap width (ui/hud.cpp
    // DrawChat wrapW) so the bar sits exactly under the messages instead of striping most of the
    // screen. The field takes what is left of the column after the "say:" prefix; the completion
    // popup under it takes the whole column.
    const float colW = std::min(io.DisplaySize.x * 0.42f, S(640.f));

    ImGui::SetNextWindowPos(ImVec2(pad, inputY), ImGuiCond_Always, ImVec2(0.f, 0.f));
    ImGui::SetNextWindowBgAlpha(0.55f);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoNav;
    float popupY = inputY + S(32.f);
    float pickerRightX = pad + colW;
    if (ImGui::Begin("##coop_chat_input", nullptr, flags)) {
        ImGui::TextDisabled("%s", l10n::T("say:"));
        ImGui::SameLine();
        const float btnSize = ImGui::GetFrameHeight();
        const float fieldW = colW - ImGui::GetCursorPosX();
        ImGui::SetNextItemWidth(fieldW > S(160.f) ? fieldW : S(160.f));
        if (g_focusPending) { ImGui::SetKeyboardFocusHere(); g_focusPending = false; }
        // The key hints live in the field's PLACEHOLDER (visible while empty)
        // instead of a trailing label -- zero width cost, same discoverability.
        const bool submitted = ImGui::InputTextWithHint(
            "##chatline", l10n::T("Enter = send, Esc = close, Up/Down = history"),
            g_buf, sizeof(g_buf),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory |
                ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_CallbackEdit |
                ImGuiInputTextFlags_CallbackAlways,
            &InputCallback);
        PublishView(ImGui::IsItemActive());
        if (!g_cycling) RefreshCompletion(g_buf, g_cursorByte);

        ImGui::SameLine(0.f, S(6.f));
        pickerRightX = ImGui::GetCursorScreenPos().x + btnSize;
        if (ui::chat_emoji_picker::DrawButton(btnSize)) g_focusPending = true;

        popupY = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y + S(4.f);
        if (submitted) {
            if (g_buf[0] != '\0') {
                // A line that begins with `/` is a command, not chat: the text after the slash goes
                // to the commands' transport, which runs it on the host.
                if (g_buf[0] == '/')
                    coop::command_sync::Submit(std::string(g_buf + 1));
                else
                    coop::chat_sync::QueueSend(std::string(g_buf));
                if (g_history.empty() || g_history.back() != g_buf) {
                    g_history.emplace_back(g_buf);
                    while (g_history.size() > kHistoryMax) g_history.pop_front();
                }
            }
            Close();
        }
    }
    ImGui::End();

    if (IsOpen()) {
        if (g_buf[0] == '/') {
            DrawCompletionPopup(pad, popupY, colW);
        } else if (const auto edit = ui::chat_emoji_popup::Draw(pad, popupY, colW)) {
            QueueEdit(*edit);
        }
        const size_t cursor = static_cast<size_t>(std::clamp(g_cursorByte, 0, static_cast<int>(std::strlen(g_buf))));
        if (const auto edit = ui::chat_emoji_picker::DrawGrid(pickerRightX, popupY, cursor)) QueueEdit(*edit);
    }

    if (chatFont) ImGui::PopFont();
}

}  // namespace ui::chat_input
