// ui/chat_input.cpp -- see ui/chat_input.h.

#include "ui/chat_input.h"

#include "l10n/l10n.h"

#include "coop/commands/command_complete.h"
#include "coop/commands/command_sync.h"
#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_sync.h"
#include "coop/player/roster.h"
#include "ui/chat_emotes.h"
#include "ui/fonts.h"
#include "ui/scale.h"

#include "imgui.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <vector>

namespace ui::chat_input {
namespace {

std::atomic<bool> g_open{false};
char g_buf[204] = {};          // render-thread only (matches ChatMessagePayload.text + NUL)
bool g_focusPending = false;   // focus the field on the first frame after Open

constexpr size_t kHistoryMax = 16;
std::deque<std::string> g_history;
int g_histPos = -1;
std::string g_liveStash;

int g_cursorByte = 0;
int g_selIdx = 0;
coop::commands::CompletionResult g_comp;
std::string g_lastCompText;
int g_lastCompCursor = -1;

struct EmojiPopupState {
    size_t replaceFrom = 0;
    size_t replaceLen = 0;
    std::vector<ui::chat_emotes::EmoteInfo> items;
    int selIdx = 0;
};
EmojiPopupState g_emojiPopup;
bool g_pickerOpen = false;

bool g_applyPending = false;
size_t g_applyFrom = 0;
size_t g_applyLen = 0;
std::string g_applyText;

bool g_cycling = false;
size_t g_cycleAnchor = 0;
size_t g_cycleLen = 0;
coop::commands::CompletionResult g_cycleComp;

bool IsEmoteChar(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-';
}

void ResetCompletion() {
    g_selIdx = 0;
    g_comp = {};
    g_emojiPopup = {};
    g_lastCompText.clear();
    g_lastCompCursor = -1;
    g_applyPending = false;
    g_cycling = false;
}

void QueueInsert(size_t from, size_t len, std::string text) {
    g_cycling = false;
    g_applyFrom = from;
    g_applyLen = len;
    g_applyText = std::move(text);
    g_applyPending = true;
    g_focusPending = true;
}

void QueueCommandInsert(const coop::commands::CompletionResult& comp, int idx, bool isTabCycle) {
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
        g_cycleLen = text.size();
    } else {
        g_cycling = false;
        g_applyFrom = 1 + comp.replaceFrom;
        g_applyLen = comp.replaceLen;
    }
    g_applyText = std::move(text);
    g_applyPending = true;
    g_focusPending = true;
}

void RefreshEmojiPopup(const char* buf, int clampedCursor) {
    g_emojiPopup = {};
    if (buf[0] == '/' || clampedCursor <= 0) return;

    int colon = -1;
    const int minPos = std::max(0, clampedCursor - 33);
    for (int i = clampedCursor - 1; i >= minPos; --i) {
        if (buf[i] == ':') {
            if (i == 0 || buf[i - 1] == ' ') colon = i;
            break;
        }
        if (!IsEmoteChar(buf[i])) break;
    }
    if (colon < 0) return;

    const int prefixLen = clampedCursor - (colon + 1);
    if (prefixLen < 1) return;

    const std::string_view prefix(buf + colon + 1, static_cast<size_t>(prefixLen));
    auto items = ui::chat_emotes::Suggest(prefix);
    if (items.empty()) return;

    g_emojiPopup.replaceFrom = static_cast<size_t>(colon);
    g_emojiPopup.replaceLen = static_cast<size_t>(clampedCursor - colon);
    g_emojiPopup.items = std::move(items);
    g_emojiPopup.selIdx = 0;
}

void RefreshCompletion(const char* buf, int cursorPos) {
    const int bufLen = static_cast<int>(std::strlen(buf));
    const int clampedCursor = std::clamp(cursorPos, 0, bufLen);

    if (buf[0] != '/') {
        g_selIdx = 0;
        g_comp = {};
        g_lastCompText.clear();
        g_lastCompCursor = -1;
        g_cycling = false;
        RefreshEmojiPopup(buf, clampedCursor);
        return;
    }

    g_emojiPopup = {};
    const int cmdCursor = std::max(1, clampedCursor);
    const std::string afterSlash(buf + 1, static_cast<size_t>(cmdCursor - 1));
    if (afterSlash == g_lastCompText && cmdCursor == g_lastCompCursor) return;
    g_lastCompText = afterSlash;
    g_lastCompCursor = cmdCursor;

    const auto catalog = coop::command_sync::CompletionSnapshot();
    if (!catalog) { g_comp = {}; return; }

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
    g_selIdx = 0;
}

void ApplyPendingTo(ImGuiInputTextCallbackData* data) {
    if (!g_applyPending) return;
    g_applyPending = false;
    const int from = std::clamp(static_cast<int>(g_applyFrom), 0, data->BufTextLen);
    const int delLen = std::clamp(static_cast<int>(g_applyLen), 0, data->BufTextLen - from);
    data->DeleteChars(from, delLen);
    data->InsertChars(from, g_applyText.c_str());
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
        if (data->Buf[0] == '/') {
            if (!g_cycling) RefreshCompletion(data->Buf, data->CursorPos);
            const auto& src = g_cycling ? g_cycleComp : g_comp;
            if (src.candidates.empty()) return 0;
            if (g_cycling) {
                const int n = static_cast<int>(src.candidates.size());
                const int dir = ImGui::GetIO().KeyShift ? -1 : 1;
                g_selIdx = (g_selIdx + dir + n) % n;
            }
            QueueCommandInsert(src, g_selIdx, true);
            ApplyPendingTo(data);
            return 0;
        }
        RefreshCompletion(data->Buf, data->CursorPos);
        if (!g_emojiPopup.items.empty()) {
            const int idx = std::clamp(g_emojiPopup.selIdx, 0,
                                       static_cast<int>(g_emojiPopup.items.size()) - 1);
            const std::string ins = ":" + g_emojiPopup.items[static_cast<size_t>(idx)].name + ": ";
            QueueInsert(g_emojiPopup.replaceFrom, g_emojiPopup.replaceLen, ins);
            ApplyPendingTo(data);
        }
        return 0;
    }

    if (data->EventFlag != ImGuiInputTextFlags_CallbackHistory) return 0;

    if (g_histPos < 0 && data->Buf[0] == '/' && !g_comp.candidates.empty()) {
        const int n = static_cast<int>(g_comp.candidates.size());
        if (data->EventKey == ImGuiKey_UpArrow) g_selIdx = (g_selIdx - 1 + n) % n;
        else if (data->EventKey == ImGuiKey_DownArrow) g_selIdx = (g_selIdx + 1) % n;
        g_cycling = false;
        return 0;
    }
    if (g_histPos < 0 && data->Buf[0] != '/' && !g_emojiPopup.items.empty()) {
        const int n = static_cast<int>(g_emojiPopup.items.size());
        if (data->EventKey == ImGuiKey_UpArrow)
            g_emojiPopup.selIdx = (g_emojiPopup.selIdx - 1 + n) % n;
        else if (data->EventKey == ImGuiKey_DownArrow)
            g_emojiPopup.selIdx = (g_emojiPopup.selIdx + 1) % n;
        return 0;
    }

    if (g_history.empty()) return 0;
    const int last = static_cast<int>(g_history.size()) - 1;
    if (data->EventKey == ImGuiKey_UpArrow) {
        if (g_histPos < 0) { g_liveStash = data->Buf; g_histPos = last; }
        else if (g_histPos > 0) --g_histPos;
    } else if (data->EventKey == ImGuiKey_DownArrow) {
        if (g_histPos < 0) return 0;
        if (g_histPos < last) ++g_histPos;
        else {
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

void DrawMutedSmiley(ImDrawList* dl, ImVec2 center, float size, bool active) {
    const float r = size * 0.44f;
    const float stroke = std::max(1.2f, size * 0.085f);
    const ImU32 col = active ? IM_COL32(204, 208, 216, 238) : IM_COL32(154, 159, 168, 210);
    const ImU32 fill = active ? IM_COL32(204, 208, 216, 26) : IM_COL32(154, 159, 168, 12);

    dl->AddCircleFilled(center, r, fill, 24);
    dl->AddCircle(center, r, col, 24, stroke);

    const float eyeDx = r * 0.36f;
    const float eyeDy = r * 0.22f;
    const float eyeR  = std::max(1.1f, r * 0.13f);
    dl->AddCircleFilled(ImVec2(center.x - eyeDx, center.y - eyeDy), eyeR, col, 12);
    dl->AddCircleFilled(ImVec2(center.x + eyeDx, center.y - eyeDy), eyeR, col, 12);

    const float kPi = 3.14159265f;
    dl->PathArcTo(ImVec2(center.x, center.y + r * 0.05f), r * 0.50f,
                  kPi * 0.18f, kPi * 0.82f, 12);
    dl->PathStroke(col, 0, stroke);
}

void DrawCommandCompletionPopup(float x, float y, float colW) {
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
                ImGui::TextDisabled("- %s", viewComp.usageDesc.c_str());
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
            if (ImGui::Selectable(c.displayText.c_str(), selected,
                                  ImGuiSelectableFlags_AllowOverlap)) {
                g_selIdx = i;
                QueueCommandInsert(viewComp, i, false);
            }
            if (!c.hint.empty()) {
                ImGui::SameLine();
                ImGui::TextDisabled("  %s", c.hint.c_str());
            }
            ImGui::PopID();
        }
        if (total > kMaxShown)
            ImGui::TextDisabled("  ... (%d/%d, Tab)", g_selIdx + 1, total);
    }
    ImGui::End();
}

void DrawEmojiAutocompletePopup(float x, float y, float colW) {
    if (g_buf[0] == '/' || g_emojiPopup.items.empty()) return;

    using ui::scale::S;
    const float w = std::min(colW, S(280.f));
    ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always);
    ImGui::SetNextWindowSizeConstraints(ImVec2(w, 0.f), ImVec2(w, S(220.f)));
    ImGui::SetNextWindowBgAlpha(0.84f);
    const ImGuiWindowFlags pflags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    if (ImGui::Begin("##coop_chat_emoji_complete", nullptr, pflags)) {
        constexpr int kMaxShown = 7;
        const int total = static_cast<int>(g_emojiPopup.items.size());
        const int start = (g_emojiPopup.selIdx >= kMaxShown) ? (g_emojiPopup.selIdx - kMaxShown + 1) : 0;
        const int end = std::min(total, start + kMaxShown);
        const double nowSec = ImGui::GetTime();
        const float iconPx = ImGui::GetTextLineHeight();
        ImDrawList* dl = ImGui::GetWindowDrawList();

        for (int i = start; i < end; ++i) {
            const auto& info = g_emojiPopup.items[static_cast<size_t>(i)];
            const bool selected = (i == g_emojiPopup.selIdx);
            ImGui::PushID(i);
            const ImVec2 rowPos = ImGui::GetCursorScreenPos();
            const std::string label = "   :" + info.name + ":";
            if (ImGui::Selectable(label.c_str(), selected, ImGuiSelectableFlags_AllowOverlap)) {
                QueueInsert(g_emojiPopup.replaceFrom, g_emojiPopup.replaceLen, ":" + info.name + ": ");
            }
            ui::chat_emotes::DrawFrame df;
            if (ui::chat_emotes::ResolveFrame(info.name, nowSec, df)) {
                ui::chat_emotes::Draw(dl, df,
                                      ImVec2(rowPos.x + iconPx * 0.5f + S(2.f), rowPos.y + iconPx * 0.5f),
                                      iconPx, 1.f, coop::chat_rich::EmoteEffect::None, nowSec);
            }
            ImGui::PopID();
        }
    }
    ImGui::End();
}

void DrawEmojiPicker(float anchorRightX, float topY) {
    if (!g_pickerOpen) return;
    const auto all = ui::chat_emotes::All();

    using ui::scale::S;
    constexpr int kCols = 6;
    const float cell = S(28.f);
    const float pad = S(8.f);
    const float winW = pad * 2.f + cell * static_cast<float>(kCols) +
                       S(4.f) * static_cast<float>(kCols - 1);

    ImGui::SetNextWindowPos(ImVec2(anchorRightX, topY), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowSizeConstraints(ImVec2(winW, 0.f), ImVec2(winW, S(240.f)));
    ImGui::SetNextWindowBgAlpha(0.88f);
    const ImGuiWindowFlags pflags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoBringToFrontOnFocus;

    if (ImGui::Begin("##coop_chat_emoji_picker", nullptr, pflags)) {
        if (all.empty()) {
            ImGui::TextDisabled("...");
        } else {
            const double nowSec = ImGui::GetTime();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            for (size_t i = 0; i < all.size(); ++i) {
                if (i % static_cast<size_t>(kCols) != 0) ImGui::SameLine(0.f, S(4.f));
                const auto& info = all[i];
                ImGui::PushID(static_cast<int>(i));
                const ImVec2 p = ImGui::GetCursorScreenPos();
                if (ImGui::InvisibleButton("##em", ImVec2(cell, cell))) {
                    const size_t cur = static_cast<size_t>(
                        std::clamp(g_cursorByte, 0, static_cast<int>(std::strlen(g_buf))));
                    QueueInsert(cur, 0, ":" + info.name + ": ");
                    g_pickerOpen = false;
                }
                const bool hov = ImGui::IsItemHovered();
                if (hov) {
                    dl->AddRectFilled(p, ImVec2(p.x + cell, p.y + cell),
                                      IM_COL32(255, 255, 255, 28), S(4.f));
                    ImGui::SetTooltip(":%s:", info.name.c_str());
                }
                ui::chat_emotes::DrawFrame df;
                if (ui::chat_emotes::ResolveFrame(info.name, nowSec, df)) {
                    ui::chat_emotes::Draw(dl, df,
                                          ImVec2(p.x + cell * 0.5f, p.y + cell * 0.5f),
                                          cell * 0.78f, 1.f,
                                          coop::chat_rich::EmoteEffect::None, nowSec);
                }
                ImGui::PopID();
            }
        }
    }
    ImGui::End();
}

}  // namespace

bool IsOpen() { return g_open.load(std::memory_order_relaxed); }

void Open() {
    g_buf[0] = '\0';
    g_focusPending = true;
    g_histPos = -1;
    g_cursorByte = 0;
    g_pickerOpen = false;
    ResetCompletion();
    (void)coop::command_sync::CompletionSnapshot();
    g_open.store(true, std::memory_order_relaxed);
    coop::chat_feed::SetChatOpen(true);
}

void Close() {
    g_open.store(false, std::memory_order_relaxed);
    g_buf[0] = '\0';
    g_histPos = -1;
    g_cursorByte = 0;
    g_pickerOpen = false;
    ResetCompletion();
    coop::chat_feed::SetChatOpen(false);
}

void Render() {
    if (!IsOpen()) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { Close(); return; }

    ui::chat_emotes::EnsureLoaded();

    ImFont* chatFont = ui::fonts::FontFor(ui::fonts::Role::Chat);
    if (chatFont) ImGui::PushFont(chatFont);

    const ImGuiIO& io = ImGui::GetIO();
    using ui::scale::S;
    const float pad = S(14.f);
    const float inputY = io.DisplaySize.y * 0.5f + S(6.f);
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
        const float btnGap = S(6.f);
        const float fieldW = colW - ImGui::GetCursorPosX();
        ImGui::SetNextItemWidth(fieldW > S(160.f) ? fieldW : S(160.f));

        if (g_focusPending) { ImGui::SetKeyboardFocusHere(); g_focusPending = false; }
        const bool submitted = ImGui::InputTextWithHint(
            "##chatline", l10n::T("Enter = send, Esc = close, Up/Down = history"),
            g_buf, sizeof(g_buf),
            ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory |
                ImGuiInputTextFlags_CallbackCompletion | ImGuiInputTextFlags_CallbackEdit |
                ImGuiInputTextFlags_CallbackAlways,
            &InputCallback);
        if (!g_cycling) RefreshCompletion(g_buf, g_cursorByte);

        ImGui::SameLine(0.f, btnGap);
        const ImVec2 bp = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##emoji_picker_btn", ImVec2(btnSize, btnSize))) {
            g_pickerOpen = !g_pickerOpen;
            g_focusPending = true;
        }
        const bool btnHovered = ImGui::IsItemHovered();
        ImDrawList* wdl = ImGui::GetWindowDrawList();
        const ImU32 bgCol = (g_pickerOpen || btnHovered)
            ? IM_COL32(52, 57, 68, 200)
            : IM_COL32(30, 33, 40, 165);
        const ImU32 brdCol = (g_pickerOpen || btnHovered)
            ? IM_COL32(130, 138, 152, 140)
            : IM_COL32(95, 100, 110, 95);
        wdl->AddRectFilled(bp, ImVec2(bp.x + btnSize, bp.y + btnSize), bgCol, S(4.f));
        wdl->AddRect(bp, ImVec2(bp.x + btnSize, bp.y + btnSize), brdCol, S(4.f));
        DrawMutedSmiley(wdl, ImVec2(bp.x + btnSize * 0.5f, bp.y + btnSize * 0.5f),
                        btnSize * 0.72f, btnHovered || g_pickerOpen);

        popupY = ImGui::GetWindowPos().y + ImGui::GetWindowSize().y + S(4.f);
        pickerRightX = bp.x + btnSize;

        if (submitted) {
            if (g_buf[0] != '\0') {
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
        if (g_buf[0] == '/')
            DrawCommandCompletionPopup(pad, popupY, colW);
        else
            DrawEmojiAutocompletePopup(pad, popupY, colW);
        DrawEmojiPicker(pickerRightX, popupY);
    }

    if (chatFont) ImGui::PopFont();
}

}  // namespace ui::chat_input