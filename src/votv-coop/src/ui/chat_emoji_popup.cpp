// ui/chat_emoji_popup.cpp -- see ui/chat_emoji_popup.h.

#include "ui/chat_emoji_popup.h"

#include "coop/comms/chat_rich.h"
#include "ui/chat_emotes.h"
#include "ui/scale.h"

#include "imgui.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace ui::chat_emoji_popup {
namespace {

struct State {
    size_t replaceFrom = 0;
    size_t replaceLen = 0;
    std::vector<std::string> names;
    int selIdx = 0;
};
State g_state;

// What the list was last derived from: the text up to the cursor, the cursor and the emote set. A frame
// where none of them moved keeps the list, and the highlight the player moved to in it.
std::string g_keyText;
int g_keyCursor = -1;
uint32_t g_keyRev = 0;

}  // namespace

void Reset() {
    g_state = {};
    g_keyText.clear();
    g_keyCursor = -1;
}

void Refresh(const char* buf, int cursorPos) {
    const int clampedCursor = std::clamp(cursorPos, 0, static_cast<int>(std::strlen(buf)));
    const uint32_t rev = ui::chat_emotes::Revision();
    const std::string_view upToCursor(buf, static_cast<size_t>(clampedCursor));
    if (clampedCursor == g_keyCursor && rev == g_keyRev && upToCursor == g_keyText) return;
    g_keyText.assign(upToCursor);
    g_keyCursor = clampedCursor;
    g_keyRev = rev;
    g_state = {};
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
    auto names = ui::chat_emotes::Suggest(prefix);
    if (names.empty()) return;

    g_state.replaceFrom = static_cast<size_t>(colon);
    g_state.replaceLen = static_cast<size_t>(clampedCursor - colon);
    g_state.names = std::move(names);
    g_state.selIdx = 0;
}

bool Visible() { return !g_state.names.empty(); }

void Move(int dir) {
    const int n = static_cast<int>(g_state.names.size());
    if (n == 0) return;
    g_state.selIdx = (g_state.selIdx + dir + n) % n;
}

std::optional<ui::chat_input::Insert> Accept() {
    if (g_state.names.empty()) return std::nullopt;
    const int idx = std::clamp(g_state.selIdx, 0, static_cast<int>(g_state.names.size()) - 1);
    return ui::chat_input::Insert{g_state.replaceFrom, g_state.replaceLen,
                                  ":" + g_state.names[static_cast<size_t>(idx)] + ": "};
}

std::optional<ui::chat_input::Insert> Draw(float x, float y, float colW) {
    std::optional<ui::chat_input::Insert> pick;
    if (g_state.names.empty()) return pick;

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
        const int total = static_cast<int>(g_state.names.size());
        const int start = (g_state.selIdx >= kMaxShown) ? (g_state.selIdx - kMaxShown + 1) : 0;
        const int end = std::min(total, start + kMaxShown);
        const float iconPx = ImGui::GetTextLineHeight();
        ImDrawList* dl = ImGui::GetWindowDrawList();

        for (int i = start; i < end; ++i) {
            const std::string& name = g_state.names[static_cast<size_t>(i)];
            const bool selected = (i == g_state.selIdx);
            ImGui::PushID(i);
            const ImVec2 rowPos = ImGui::GetCursorScreenPos();
            // The shortcode as typed, behind room for the icon drawn over the row's left edge.
            const std::string label = "   :" + name + ":";
            if (ImGui::Selectable(label.c_str(), selected, ImGuiSelectableFlags_AllowOverlap)) {
                pick = ui::chat_input::Insert{g_state.replaceFrom, g_state.replaceLen, ":" + name + ": "};
            }
            ui::chat_emotes::DrawFrame df;
            if (ui::chat_emotes::ResolveFrame(name, df)) {
                ui::chat_emotes::Draw(dl, df,
                                      ImVec2(rowPos.x + iconPx * 0.5f + S(2.f), rowPos.y + iconPx * 0.5f),
                                      iconPx, 1.f, coop::chat_rich::EmoteEffect::None, 0.0);
            }
            ImGui::PopID();
        }
    }
    ImGui::End();
    return pick;
}

}  // namespace ui::chat_emoji_popup
