#include "ui/host_save_picker.h"

#include "ui/server_browser.h"
#include "coop/session/join_progress.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/session/host_mode.h"
#include "coop/net/master_slots.h"
#include "coop/net/player_limit.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "ui/scale.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/save_browser.h"

#include "imgui.h"
#include "ue_wrap/world/game_mode.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace ui::host_save_picker {
namespace {

namespace sm = coop::session_manager;
namespace sb = ue_wrap::save_browser;
using ui::scale::S;

std::string HostPassword() {
    return coop::config::ResolveString(::coop::config_registry::rows::net_lobby_password);
}

std::atomic<bool> g_open{false};

std::vector<sb::SaveInfo> g_saves;
int  g_selected = -1;
int  g_selectedBackup = -1;
int  g_newMode = 0;
char g_newName[64] = "";
std::wstring g_conflictSlot;
std::string g_hostName = "My VOTV Server";
bool g_hostLocked = false;
int  g_connMode = 0;
bool g_hideDirect = false;
long g_directPort = static_cast<long>(coop::net::kDefaultPort);

coop::session::HostMode HostModeFromPicker() {
    return coop::session::HostMode{
        g_connMode == 1 ? coop::session::Reachability::Direct
                        : coop::session::Reachability::Brokered,
        !(g_connMode == 1 && g_hideDirect)};
}

std::string W2U(const std::wstring& w) {
    return coop::text::ToUtf8(w);
}

const sb::SaveInfo* SelectedTarget() {
    if (g_selected < 0 || g_selected >= static_cast<int>(g_saves.size())) return nullptr;
    const sb::SaveInfo& parent = g_saves[static_cast<size_t>(g_selected)];
    if (g_selectedBackup >= 0 && g_selectedBackup < static_cast<int>(parent.backups.size()))
        return &parent.backups[static_cast<size_t>(g_selectedBackup)];
    return &parent;
}

void DoHostExisting(const sb::SaveInfo& info);
void AskOrHostExisting(const sb::SaveInfo& info) {
    if (info.versionConflict) { g_conflictSlot = info.slot; return; }
    DoHostExisting(info);
}

void DoHostExisting(const sb::SaveInfo& info) {
    sm::SaveChoice c;
    c.newGame = false;
    c.slot = W2U(info.slot);
    const std::string label = W2U(info.displayName.empty() ? info.slot : info.displayName);
    coop::net::Refusal refused;
    if (!sm::HostWithSave(c, g_hostName, g_hostLocked, HostPassword(),
                          coop::net::master_slots::Selected().url, HostModeFromPicker(), &refused)) {
        UE_LOGW("host_save_picker: HOST existing '%s' rejected", c.slot.c_str());
        return;
    }
    coop::join_progress::BeginHostBoot(label);
    Close();
    ui::server_browser::Close();
}

void DoHostNew() {
    if (g_newName[0] == '\0') return;
    sm::SaveChoice c;
    c.newGame = true;
    c.newName = g_newName;
    c.mode = static_cast<uint8_t>(g_newMode);
    coop::net::Refusal refused;
    if (!sm::HostWithSave(c, g_hostName, g_hostLocked, HostPassword(),
                          coop::net::master_slots::Selected().url, HostModeFromPicker(), &refused)) {
        UE_LOGW("host_save_picker: HOST NEW '%s' rejected", g_newName);
        return;
    }
    coop::join_progress::BeginHostBoot(g_newName);
    Close();
    ui::server_browser::Close();
}

}  // namespace

void Open(const std::string& hostName, bool locked) {
    g_hostName = hostName.empty() ? std::string("My VOTV Server") : hostName;
    g_hostLocked = locked;
    g_selected = -1;
    g_selectedBackup = -1;
    g_conflictSlot.clear();
    g_directPort = coop::config::ResolveInt(coop::config_registry::rows::net_port);
    g_open.store(true, std::memory_order_relaxed);
    sb::RefreshAsync();
}

void Close() { g_open.store(false, std::memory_order_relaxed); }
bool IsOpen() { return g_open.load(std::memory_order_relaxed); }

void Render() {
    if (!IsOpen()) return;
    sb::CopySaves(g_saves);
    if (g_selected >= static_cast<int>(g_saves.size())) {
        g_selected = -1;
        g_selectedBackup = -1;
    }
    if (g_selected >= 0 &&
        g_selectedBackup >= static_cast<int>(g_saves[static_cast<size_t>(g_selected)].backups.size())) {
        g_selectedBackup = -1;
    }

    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(840.0f), S(560.0f)), ImGuiCond_Appearing);

    bool open = true;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("Multivoid  -  Host Game###coop_save_picker", &open, flags)) {
        ImGui::TextColored(ImVec4(1.0f, 0.486f, 0.0f, 1.0f), "WORLD & BACKUPS");
        ImGui::SameLine();
        if (ImGui::SmallButton("Refresh")) sb::RefreshAsync();
        ImGui::SameLine();
        ImGui::TextDisabled("(%s)", sb::Status().c_str());
        ImGui::Spacing();

        const float footer = ImGui::GetFrameHeightWithSpacing() * 5.0f;
        const float leftW  = ImGui::GetContentRegionAvail().x * 0.60f;
        if (ImGui::BeginChild("##saves_left", ImVec2(leftW, -footer), true)) {
            const ImGuiTableFlags tflags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                           ImGuiTableFlags_ScrollY;
            if (ImGui::BeginTable("##savelist", 4, tflags)) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("Name",    ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Mode",    ImGuiTableColumnFlags_WidthFixed, S(75.0f));
                ImGui::TableSetupColumn("Day",     ImGuiTableColumnFlags_WidthFixed, S(48.0f));
                ImGui::TableSetupColumn("Backups", ImGuiTableColumnFlags_WidthFixed, S(64.0f));
                ImGui::TableHeadersRow();

                for (int i = 0; i < static_cast<int>(g_saves.size()); ++i) {
                    const sb::SaveInfo& s = g_saves[static_cast<size_t>(i)];
                    ImGui::TableNextRow();
                    ImGui::PushID(i);

                    ImGui::TableSetColumnIndex(0);
                    const std::string disp = W2U(s.displayName.empty() ? s.slot : s.displayName);
                    if (ImGui::Selectable(disp.c_str(), g_selected == i,
                                          ImGuiSelectableFlags_SpanAllColumns |
                                          ImGuiSelectableFlags_AllowDoubleClick)) {
                        if (g_selected != i) {
                            g_selected = i;
                            g_selectedBackup = -1;
                        }
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) AskOrHostExisting(s);
                    }
                    ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(W2U(s.modeLabel).c_str());
                    ImGui::TableSetColumnIndex(2); ImGui::Text("%d", s.day);
                    ImGui::TableSetColumnIndex(3);
                    if (!s.backups.empty()) ImGui::Text("%zu", s.backups.size());
                    else                    ImGui::TextDisabled("-");

                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
        }
        ImGui::EndChild();

        ImGui::SameLine();
        if (ImGui::BeginChild("##saves_right", ImVec2(0.0f, -footer), true)) {
            if (const sb::SaveInfo* target = SelectedTarget()) {
                const sb::SaveInfo& parent = g_saves[static_cast<size_t>(g_selected)];
                ImGui::TextColored(ImVec4(1.0f, 0.486f, 0.0f, 1.0f), "SAVE DETAILS");
                ImGui::TextUnformatted(W2U(target->displayName.empty() ? target->slot : target->displayName).c_str());
                ImGui::Text("Mode: %s  |  Day %d", W2U(target->modeLabel).c_str(), target->day);
                ImGui::Text("Points: %d  |  HP: %.0f/%.0f", target->points, target->health, target->maxHealth);
                if (target->versionConflict) {
                    ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "Version: %s (conflict)",
                                       target->version.empty() ? "unk!" : W2U(target->version).c_str());
                } else {
                    ImGui::TextDisabled("Version: %s", W2U(target->version).c_str());
                }
                ImGui::Separator();
                ImGui::TextColored(ImVec4(1.0f, 0.486f, 0.0f, 1.0f), "BACKUPS (%zu)", parent.backups.size());
                if (ImGui::BeginChild("##backups_list", ImVec2(0.0f, 0.0f), false)) {
                    char mainLbl[128];
                    std::snprintf(mainLbl, sizeof(mainLbl), "[Main] Current save (day %d, %d pts)",
                                  parent.day, parent.points);
                    if (ImGui::Selectable(mainLbl, g_selectedBackup == -1,
                                          ImGuiSelectableFlags_AllowDoubleClick)) {
                        g_selectedBackup = -1;
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) AskOrHostExisting(parent);
                    }
                    for (int b = 0; b < static_cast<int>(parent.backups.size()); ++b) {
                        const sb::SaveInfo& bk = parent.backups[static_cast<size_t>(b)];
                        char bLbl[160];
                        std::snprintf(bLbl, sizeof(bLbl), "%s  (day %d, %d pts)",
                                      W2U(bk.backupLabel.empty() ? bk.slot : bk.backupLabel).c_str(),
                                      bk.day, bk.points);
                        if (ImGui::Selectable(bLbl, g_selectedBackup == b,
                                              ImGuiSelectableFlags_AllowDoubleClick)) {
                            g_selectedBackup = b;
                            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) AskOrHostExisting(bk);
                        }
                    }
                }
                ImGui::EndChild();
            } else {
                ImGui::TextColored(ImVec4(1.0f, 0.486f, 0.0f, 1.0f), "NEW GAME");
                ImGui::TextDisabled("Select a save on the left or create a new world:");
                ImGui::Spacing();
                ImGui::SetNextItemWidth(-1.0f);
                const bool nameEnter = ImGui::InputTextWithHint(
                    "##newname", "save name", g_newName, sizeof(g_newName),
                    ImGuiInputTextFlags_EnterReturnsTrue);
                constexpr int kPickerModes[] = {0, 1, 4, 6, 5, 7};
                for (int i = 0; i < 6; ++i) {
                    const int m = kPickerModes[i];
                    const wchar_t* lbl = ue_wrap::game_mode::Name(m);
                    if (!lbl || !lbl[0]) continue;
                    if (i > 0 && (i % 3) != 0) ImGui::SameLine();
                    if (ImGui::RadioButton(W2U(lbl).c_str(), g_newMode == m)) g_newMode = m;
                }
                ImGui::Spacing();
                const bool canNew = g_newName[0] != '\0';
                if (!canNew) ImGui::BeginDisabled();
                if (ImGui::Button("New Game & Host", ImVec2(-1.0f, 0.0f)) || (nameEnter && canNew))
                    DoHostNew();
                if (!canNew) ImGui::EndDisabled();
            }
        }
        ImGui::EndChild();

        ImGui::Separator();
        ImGui::TextUnformatted("Connection:");
        ImGui::SameLine();
        if (ImGui::RadioButton("AUTOMATIC (recommended)", g_connMode == 0)) g_connMode = 0;
        ImGui::SameLine();
        if (ImGui::RadioButton("DIRECT (port forward)", g_connMode == 1)) g_connMode = 1;
        if (g_connMode == 1) {
            ImGui::SameLine();
            ImGui::Checkbox("Hide from browser", &g_hideDirect);
            ImGui::TextDisabled("Requires UDP port %ld forwarded.", g_directPort);
        } else {
            ImGui::TextDisabled("Works without router setup; relays automatically when needed.");
        }

        ImGui::Separator();
        const sb::SaveInfo* target = SelectedTarget();
        if (!target) ImGui::BeginDisabled();
        if (ImGui::Button("Host selected", ImVec2(S(160.0f), 0.0f)) && target)
            AskOrHostExisting(*target);
        if (!target) ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(S(90.0f), 0.0f))) open = false;
        ImGui::SameLine(0.0f, S(18.0f));
        ImGui::TextColored(ImVec4(1.0f, 0.67f, 0.0f, 1.0f), "Lobby: %s%s  (max %d)",
                           g_hostName.c_str(), g_hostLocked ? "  [locked]" : "", coop::net::player_limit::Max());

        if (!g_conflictSlot.empty()) {
            const sb::SaveInfo* held = SelectedTarget();
            if (!held || held->slot != g_conflictSlot) g_conflictSlot.clear();
            else {
                ImGui::OpenPopup("Conflict version!###coop_save_conflict");
                ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                                        ImGuiCond_Always, ImVec2(0.5f, 0.5f));
                if (ImGui::BeginPopupModal("Conflict version!###coop_save_conflict", nullptr,
                                           ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
                    ImGui::Text("This save was made in another version of the game.");
                    ImGui::Text("Save: %s", held->version.empty() ? "unknown" : W2U(held->version).c_str());
                    ImGui::Text("Game: %s", W2U(sb::GameVersion()).c_str());
                    ImGui::Spacing();
                    const sb::SaveInfo launch = *held;
                    if (ImGui::Button("Launch anyways", ImVec2(S(150.0f), 0.0f))) {
                        g_conflictSlot.clear();
                        ImGui::CloseCurrentPopup();
                        DoHostExisting(launch);
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Return", ImVec2(S(100.0f), 0.0f))) {
                        g_conflictSlot.clear();
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }
            }
        }
    }
    ImGui::End();

    if (!open) Close();
}

}  // namespace ui::host_save_picker