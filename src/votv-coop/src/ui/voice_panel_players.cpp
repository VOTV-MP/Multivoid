// ui/voice_panel_players.cpp -- see ui/voice_panel_players.h.

#include "ui/voice_panel_players.h"

#include "coop/player/roster.h"
#include "coop/voice/voice_chat.h"
#include "l10n/l10n.h"
#include "ui/scale.h"
#include "ui/voice_icons.h"

#include "imgui.h"

#include <cctype>
#include <cstring>
#include <vector>

namespace ui::voice_panel_players {
namespace {

namespace VC = coop::voice_chat;

// A volume at or under this is "muted for me": the scoreboard's rule, the same one voice_chat's setter makes.
constexpr float kMutedVolume = 0.001f;

char g_filter[64] = {};
std::vector<int> g_shown;   // indices into the roster snapshot's rows, reused every frame

// Whether `name` contains `needle`, ignoring ASCII case (UTF-8 bytes above 127 compare as they are).
bool Contains(const char* name, const char* needle) {
    const size_t n = std::strlen(needle);
    for (const char* p = name; *p; ++p) {
        size_t i = 0;
        while (i < n && p[i] && std::tolower(static_cast<unsigned char>(p[i])) == std::tolower(static_cast<unsigned char>(needle[i]))) ++i;
        if (i == n) return true;
    }
    return n == 0;
}

void DrawRow(const coop::roster::Row& r, const VC::UiSnapshot& voice) {
    using ui::scale::S;
    const int slot = r.slot;
    const float volume = VC::SlotVolume(slot);
    const bool silenced = volume <= kMutedVolume;
    const auto icon = static_cast<VC::VoiceIcon>(voice.icons[slot]);
    // As the scoreboard draws it: a locally silenced player shows the muted glyph dimmed, an idle one a dim mic outline.
    const bool idle = !silenced && icon == VC::VoiceIcon::None;
    const VC::VoiceIcon shown = silenced ? VC::VoiceIcon::MicMuted : idle ? VC::VoiceIcon::Talking : icon;

    ImGui::PushID(slot);
    const float ih = ImGui::GetTextLineHeight();
    const ImVec2 cell = ImGui::GetCursorScreenPos();
    ImGui::Dummy(ImVec2(S(20.0f), ih));
    ui::voice_icons::Draw(ImGui::GetWindowDrawList(), ImVec2(cell.x + S(10.0f), cell.y + ih * 0.5f), ih * 0.95f, shown,
                          silenced ? 0.55f : idle ? 0.30f : 1.0f);
    ImGui::SameLine();
    ImGui::TextUnformatted(r.nick[0] ? r.nick : l10n::T("Remote player"));
    ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(l10n::T("Mute for me")).x - ImGui::GetFrameHeight() -
                    ImGui::GetStyle().ItemInnerSpacing.x);
    bool mute = silenced;
    if (ImGui::Checkbox(l10n::Label(l10n::T("Mute for me"), "mute_for_me"), &mute)) VC::SetSlotVolume(slot, mute ? 0.0f : 1.0f);
    float v = volume;
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::SliderFloat("##pvol", &v, 0.0f, 2.0f, l10n::T("volume %.2fx"))) VC::SetSlotVolume(slot, v);
    ImGui::PopID();
}

}  // namespace

void Draw(const VC::UiSnapshot& voice) {
    using ui::scale::S;
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(l10n::T("Players"));
    ImGui::SameLine();
    ImGui::TextDisabled("(?)");
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", l10n::T("Your own volume for each player's voice; only you hear the change."));
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##playerfilter", l10n::T("Filter by name"), g_filter, sizeof(g_filter));

    coop::roster::Snapshot rs;
    coop::roster::GetSnapshot(rs);
    g_shown.clear();
    for (int i = 0; i < rs.count; ++i) {
        const coop::roster::Row& r = rs.rows[i];
        if (r.isLocal || !r.connected || r.slot < 0 || r.slot >= static_cast<int>(coop::players::kMaxPeers)) continue;
        if (g_filter[0] && !Contains(r.nick, g_filter)) continue;
        g_shown.push_back(i);
    }

    if (ImGui::BeginChild("##playerslist", ImVec2(0.0f, S(330.0f)), true)) {
        if (g_shown.empty()) ImGui::TextDisabled("%s", l10n::T("No other players"));
        // Two lines a row (the name and its checkbox, then the slider) and a rule between: the clipper needs the one height.
        const float rowHeight = 2.0f * ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y * 2.0f;
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(g_shown.size()), rowHeight);
        while (clipper.Step()) {
            for (int k = clipper.DisplayStart; k < clipper.DisplayEnd; ++k) {
                DrawRow(rs.rows[g_shown[static_cast<size_t>(k)]], voice);
                ImGui::Separator();
            }
        }
    }
    ImGui::EndChild();
}

}  // namespace ui::voice_panel_players
