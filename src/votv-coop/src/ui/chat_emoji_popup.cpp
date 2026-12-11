// ui/chat_emoji_popup.cpp -- see ui/chat_emoji_popup.h.

#include "ui/chat_emoji_popup.h"

#include "coop/comms/chat_rich.h"
#include "ui/chat_emotes.h"
#include "ui/scale.h"

#include "imgui.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace ui::chat_emoji_popup {
namespace {

struct State {
    size_t replaceFrom = 0;
    size_t replaceLen = 0;
    std::vector<ui::chat_emotes::EmoteInfo> items;
    int selIdx = 0;
};
State g_state;

}  // namespace

void Reset() { g_state = {}; }

void Refresh(const char* buf, int cursorPos) {
    g_state = {};
    const int clampedCursor = std::clamp(cursorPos, 0, static_cast<int>(std::strlen(buf)));
    if (buf[0] == '/' || clampedCursor <= 0) return;

    int colon = -1;
    const int minPos = std::max(0, clampedCursor - 33);
    for (int i = clampedCursor - 1; i >= minPos; --i) {
        if (buf[i] == ':') {
            if (i == 0 || buf[i - 1] == ' ') colon = i;
            break;
        }
        if (!coop::chat_rich::IsEmoteChar(buf[i])) break;
    }
    if (colon < 0) return;

    const int prefixLen = clampedCursor - (colon + 1);
    if (prefixLen < 1) return;

    const std::string_view prefix(buf + colon + 1, static_cast<size_t>(prefixLen));
    auto items = ui::chat_emotes::Suggest(prefix);
    if (items.empty()) return;

    g_state.replaceFrom = static_cast<size_t>(colon);
    g_state.replaceLen = static_cast<size_t>(clampedCursor - colon);
    g_state.items = std::move(items);
    g_state.selIdx = 0;
}

bool Visible() { return !g_state.items.empty(); }

void Move(int dir) {
    const int n = static_cast<int>(g_state.items.size());
    if (n == 0) return;
    g_state.selIdx = (g_state.selIdx + dir + n) % n;
}

std::optional<ui::chat_input::Insert> Accept() {
    if (g_state.items.empty()) return std::nullopt;
    const int idx = std::clamp(g_state.selIdx, 0, static_cast<int>(g_state.items.size()) - 1);
    return ui::chat_input::Insert{g_state.replaceFrom, g_state.replaceLen,
                                  ":" + g_state.items[static_cast<size_t>(idx)].name + ": "};
}

std::optional<ui::chat_input::Insert> Draw(float x, float y, float colW) {
    std::optional<ui::chat_input::Insert> pick;
    if (g_state.items.empty()) return pick;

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
        const int total = static_cast<int>(g_state.items.size());
        const int start = (g_state.selIdx >= kMaxShown) ? (g_state.selIdx - kMaxShown + 1) : 0;
        const int end = std::min(total, start + kMaxShown);
        const double nowSec = ImGui::GetTime();
        const float iconPx = ImGui::GetTextLineHeight();
        ImDrawList* dl = ImGui::GetWindowDrawList();

        for (int i = start; i < end; ++i) {
            const auto& info = g_state.items[static_cast<size_t>(i)];
            const bool selected = (i == g_state.selIdx);
            ImGui::PushID(i);
            const ImVec2 rowPos = ImGui::GetCursorScreenPos();
            const std::string label = "   :" + info.name + ":";
            if (ImGui::Selectable(label.c_str(), selected, ImGuiSelectableFlags_AllowOverlap)) {
                pick = ui::chat_input::Insert{g_state.replaceFrom, g_state.replaceLen,
                                              ":" + info.name + ": "};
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
    return pick;
}

}  // namespace ui::chat_emoji_popup
