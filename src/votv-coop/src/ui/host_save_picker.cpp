// ui/host_save_picker.cpp -- see ui/host_save_picker.h.

#include "ui/host_save_picker.h"

#include "ui/server_browser.h"
#include "coop/session/join_progress.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"   // kDefaultPort -- was reaching it only transitively
#include "coop/session/host_mode.h"
#include "coop/net/master_slots.h"  // the chosen master, where the lobby is announced
#include "coop/net/player_limit.h"   // Max: the limit the picker shows beside the lobby name
#include "coop/session/session_manager.h"
#include "ui/scale.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/save_browser.h"

#include "imgui.h"
#include "ue_wrap/world/game_mode.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace ui::host_save_picker {
namespace {

namespace sm = coop::session_manager;

// THE FALLBACK SURFACE HAS NO PASSWORD FIELD, so its `locked` checkbox uses whatever the
// native hosting flow last stored. Empty means the session is hosted OPEN and says so --
// `HostWithSave` downgrades rather than announcing a lock nothing can enforce. Keeping the
// checkbox working at all is the emergency-surface policy; giving it its own editor is the
// new feature that policy forbids.
std::string HostPassword() {
    return coop::config::ResolveString(::coop::config_registry::rows::net_lobby_password);
}
namespace sb = ue_wrap::save_browser;
using ui::scale::S;

std::atomic<bool> g_open{false};

// Render-thread-only UI state.
std::vector<sb::SaveInfo> g_saves;
int  g_selected = -1;
int  g_selectedBackup = -1;  // -1 = the main save, >=0 = g_saves[g_selected].backups[g_selectedBackup]
char g_newName[64] = "";
// The save held at the version warning, by slot name (the list re-sorts under an open window).
// Empty = no warning up.
std::wstring g_conflictSlot;
// Lobby host params captured from the server browser on Open().
std::string g_hostName = "My VOTV Server";
bool g_hostLocked = false;
// Connection selector: 0 = AUTOMATIC (P2P/ICE -- direct when the NAT allows it,
// relay automatically otherwise; nothing to configure), 1 = DIRECT (LanDirect UDP
// listen; needs the port forwarded, and friends join through Direct Connect or the
// browser). Two states, and there is no third: "LAN only" was never a transport of
// its own. AUTOMATIC is ALWAYS listed -- the master is a relay game's only
// rendezvous, so a hidden AUTOMATIC game is unjoinable (hide it in-game through
// the scoreboard once friends are in). g_hideDirect is the DIRECT-only "don't list
// me" toggle; friends can still Direct Connect by IP.
int  g_connMode = 0;
bool g_hideDirect = false;

// ONE PLACE THE PICKER'S TWO WIDGETS BECOME A MODE, so the two Host buttons below cannot
// drift apart -- they each spelled the mapping out by hand, which is two chances to get
// the polarity backwards.
coop::session::HostMode HostModeFromPicker() {
    return coop::session::HostMode{
        g_connMode == 1 ? coop::session::Reachability::Direct
                        : coop::session::Reachability::Brokered,
        !(g_connMode == 1 && g_hideDirect)};
}
// The listen port, read ONCE per open (see Open()). Seeded with the compiled default so a
// draw that somehow precedes an Open still prints a true number rather than 0.
long g_directPort = static_cast<long>(coop::net::kDefaultPort);

// Slot/display names are ASCII; downconvert wide->narrow for ImGui (non-ASCII -> '?').
std::string W2A(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

// What "Host selected" hosts: the selected backup when one is chosen, else the selected main save.
const sb::SaveInfo* SelectedTarget() {
    if (g_selected < 0 || g_selected >= static_cast<int>(g_saves.size())) return nullptr;
    const sb::SaveInfo& parent = g_saves[static_cast<size_t>(g_selected)];
    if (g_selectedBackup >= 0 && g_selectedBackup < static_cast<int>(parent.backups.size()))
        return &parent.backups[static_cast<size_t>(g_selectedBackup)];
    return &parent;
}

// Hosting a save of another game version stops at a warning first, as the game's own slot menu
// does ("Conflict version!", the two versions, launch anyways or return).
void DoHostExisting(const sb::SaveInfo& info);
void AskOrHostExisting(const sb::SaveInfo& info) {
    if (info.versionConflict) { g_conflictSlot = info.slot; return; }
    DoHostExisting(info);
}

void DoHostExisting(const sb::SaveInfo& info) {
    sm::SaveChoice c;
    c.newGame = false;
    c.slot = W2A(info.slot);
    const std::string label = W2A(info.displayName.empty() ? info.slot : info.displayName);
    // Raise the host-boot cover only if the host action is ACCEPTED -- it hides the menu
    // so the user can't wander into the browser and connect to their own lobby while the
    // world loads, and gives "Starting your server -- loading <world>" feedback.
    // DriveHostBootIfPending Reset()s it on session-start/failure; if HostWithSave is
    // rejected (busy, or this build starts no session) there is no pending boot to Reset, so we
    // must NOT raise it.
    coop::net::Refusal refused;
    if (!sm::HostWithSave(c, g_hostName, g_hostLocked, HostPassword(),
                          coop::net::master_slots::Selected().url, HostModeFromPicker(), &refused)) {
        UE_LOGW("host_save_picker: HOST existing '%s' rejected (%s) -- leaving picker open", c.slot.c_str(),
                refused.code != coop::net::EndReason::None ? coop::net::Describe(refused.code).id : "busy");
        return;
    }
    coop::join_progress::BeginHostBoot(label);
    UE_LOGI("host_save_picker: HOST existing save '%s'", c.slot.c_str());
    Close();
    ui::server_browser::Close();
}

void DoHostNew() {
    if (g_newName[0] == '\0') return;
    sm::SaveChoice c;
    c.newGame = true;
    c.newName = g_newName;
    // Story: a NEW game in any other mode needs the native map picker (cbox_sboxLevel), which
    // this window does not carry. Hosting an EXISTING save of any mode works, and the joiner
    // then comes up in it.
    c.mode = ue_wrap::game_mode::kStory;
    // A brand-new game's load is the SLOWEST host boot (the save isn't loadable for tens
    // of seconds), so the no-feedback window was the worst here -- this is exactly where
    // the user self-joined. Cover the menu the instant the action is accepted.
    coop::net::Refusal refused;
    if (!sm::HostWithSave(c, g_hostName, g_hostLocked, HostPassword(),
                          coop::net::master_slots::Selected().url, HostModeFromPicker(), &refused)) {
        UE_LOGW("host_save_picker: HOST NEW '%s' rejected (%s) -- leaving picker open", g_newName,
                refused.code != coop::net::EndReason::None ? coop::net::Describe(refused.code).id : "busy");
        return;
    }
    coop::join_progress::BeginHostBoot(g_newName);
    UE_LOGI("host_save_picker: HOST NEW story game '%s'", g_newName);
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
    // RESOLVED ON OPEN, NEVER IN Render(). `ResolveInt` reaches `ReadIniValue`, which
    // takes a global mutex and OPENS AND LINE-SCANS multivoid.ini -- and `Render()` is
    // an ImGui draw, so reading it there is file I/O every frame the window is up. The
    // port cannot change while this window is open, so once is enough -- the same
    // contract `RefreshAsync` states on the line below.
    g_directPort = coop::config::ResolveInt(coop::config_registry::rows::net_port);
    g_open.store(true, std::memory_order_relaxed);
    sb::RefreshAsync();  // on-open scan (per the RefreshAsync contract: not per-frame)
}

void Close() { g_open.store(false, std::memory_order_relaxed); }
bool IsOpen() { return g_open.load(std::memory_order_relaxed); }

void Render() {
    if (!IsOpen()) return;
    sb::CopySaves(g_saves);  // cheap copy of the cached list (render thread)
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
    ImGui::SetNextWindowSize(ImVec2(S(720.0f), S(520.0f)), ImGuiCond_Appearing);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(8.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16.0f), S(14.0f)));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.06f, 0.07f, 0.09f, 0.98f));

    bool open = true;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("Host Game  -  choose a world###coop_save_picker", &open, flags)) {
        ImGui::TextUnformatted("Pick a save to host, or start a New Game:");
        ImGui::SameLine();
        if (ImGui::SmallButton("Refresh")) sb::RefreshAsync();
        ImGui::SameLine();
        ImGui::TextDisabled("(%s)", sb::Status().c_str());
        ImGui::Spacing();

        // The save list (native metadata read off each UsaveSlot_C).
        const float footer = ImGui::GetFrameHeightWithSpacing() * 3.4f;
        // Two panes: the saves on the left, the selected save's backups on the right.
        const float leftW = ImGui::GetContentRegionAvail().x * 0.66f;
        const ImGuiTableFlags tflags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                       ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
                                       ImGuiTableFlags_PadOuterX;
        if (ImGui::BeginTable("##savelist", 6, tflags, ImVec2(leftW, -footer))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Name",    ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Mode",    ImGuiTableColumnFlags_WidthFixed, S(80.0f));
            ImGui::TableSetupColumn("Day",     ImGuiTableColumnFlags_WidthFixed, S(50.0f));
            ImGui::TableSetupColumn("Health",  ImGuiTableColumnFlags_WidthFixed, S(64.0f));
            ImGui::TableSetupColumn("Version", ImGuiTableColumnFlags_WidthFixed, S(70.0f));
            ImGui::TableSetupColumn("Backups", ImGuiTableColumnFlags_WidthFixed, S(64.0f));
            ImGui::TableHeadersRow();

            for (int i = 0; i < static_cast<int>(g_saves.size()); ++i) {
                const sb::SaveInfo& s = g_saves[i];
                ImGui::TableNextRow();
                ImGui::PushID(i);

                ImGui::TableSetColumnIndex(0);
                const std::string disp = W2A(s.displayName.empty() ? s.slot : s.displayName);
                if (ImGui::Selectable(disp.c_str(), g_selected == i,
                                      ImGuiSelectableFlags_SpanAllColumns |
                                      ImGuiSelectableFlags_AllowDoubleClick)) {
                    if (g_selected != i) {
                        g_selected = i;
                        g_selectedBackup = -1;
                    }
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) AskOrHostExisting(s);
                }
                ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(W2A(s.modeLabel).c_str());
                ImGui::TableSetColumnIndex(2); ImGui::Text("%d", s.day);
                ImGui::TableSetColumnIndex(3); ImGui::Text("%.0f/%.0f", s.health, s.maxHealth);
                ImGui::TableSetColumnIndex(4);
                if (s.versionConflict) ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "%s",
                                                          s.version.empty() ? "unk!" : W2A(s.version).c_str());
                else                   ImGui::TextDisabled("%s", W2A(s.version).c_str());
                ImGui::TableSetColumnIndex(5);
                if (!s.backups.empty()) ImGui::Text("%zu", s.backups.size());
                else                    ImGui::TextDisabled("-");

                ImGui::PopID();
            }
            ImGui::EndTable();
        }

        ImGui::SameLine();
        if (ImGui::BeginChild("##saves_right", ImVec2(0.0f, -footer), true)) {
            if (g_selected >= 0 && g_selected < static_cast<int>(g_saves.size())) {
                const sb::SaveInfo& parent = g_saves[static_cast<size_t>(g_selected)];
                ImGui::TextUnformatted("BACKUPS");
                ImGui::TextDisabled("%zu for this save", parent.backups.size());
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
                                  W2A(bk.backupLabel.empty() ? bk.slot : bk.backupLabel).c_str(),
                                  bk.day, bk.points);
                    if (ImGui::Selectable(bLbl, g_selectedBackup == b,
                                          ImGuiSelectableFlags_AllowDoubleClick)) {
                        g_selectedBackup = b;
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) AskOrHostExisting(bk);
                    }
                }
            } else {
                ImGui::TextDisabled("Select a save to see its backups.");
            }
        }
        ImGui::EndChild();

        // New Game (Story) row.
        ImGui::Separator();
        ImGui::TextUnformatted("New Game (Story):");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(S(220.0f));
        // Enter in the name field = the primary action: a text field with one obvious
        // action submits on Enter.
        const bool nameEnter = ImGui::InputTextWithHint(
            "##newname", "save name", g_newName, sizeof(g_newName),
            ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        const bool canNew = g_newName[0] != '\0';
        if (!canNew) ImGui::BeginDisabled();
        if (ImGui::Button("New Game & Host") || (nameEnter && canNew)) DoHostNew();
        if (!canNew) ImGui::EndDisabled();

        // Connection type + visibility. Plain labels, with the technical depth in the hint
        // lines. TURN is deliberately NOT a choice: it is the automatic fallback inside
        // AUTOMATIC's ICE.
        ImGui::Separator();
        ImGui::TextUnformatted("Connection:");
        ImGui::SameLine();
        // Two, not three -- "LAN only" was never a third transport. See
        // coop/session/host_mode.h; the fallback surface tracks the native one so a player
        // who switches between them is not offered a different set of choices.
        if (ImGui::RadioButton("AUTOMATIC (recommended)", g_connMode == 0)) g_connMode = 0;
        ImGui::SameLine();
        if (ImGui::RadioButton("DIRECT (you forward a port)", g_connMode == 1)) g_connMode = 1;
        if (g_connMode == 1) {
            // THE PORT IS RESOLVED, NOT SPELLED. A literal here would be right for a default
            // install and a lie for anyone who set net.port -- and it is the number the player
            // is about to type into a router. From the ON-OPEN cache, not a live resolve: see
            // Open().
            ImGui::TextDisabled("Requires UDP port %ld forwarded to this PC. Friends join from",
                                g_directPort);
            ImGui::TextDisabled("the server browser or Direct Connect. Not sure? Use AUTO.");
            ImGui::TextDisabled("Friends on your own network can join with no forwarding at all.");
            ImGui::Checkbox("Hide from server browser (friends Direct Connect by IP)", &g_hideDirect);
            if (g_hideDirect)
                ImGui::TextDisabled("Hidden: nothing is sent to the master server at any point.");
        } else {
            ImGui::TextDisabled("Connects directly when your network allows it, relays automatically");
            ImGui::TextDisabled("otherwise. Works without any router setup. Always listed -- hide it");
            ImGui::TextDisabled("in-game from the scoreboard once your friends have joined.");
        }

        // Footer: Host the selected save / Cancel + the lobby params.
        ImGui::Separator();
        const sb::SaveInfo* target = SelectedTarget();
        if (!target) ImGui::BeginDisabled();
        if (ImGui::Button("Host selected save", ImVec2(S(170.0f), 0.0f)) && target)
            AskOrHostExisting(*target);
        if (!target) ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(S(90.0f), 0.0f))) open = false;
        ImGui::SameLine(0.0f, S(18.0f));
        ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.00f, 1.0f), "Lobby: %s%s  (max %d)",
                           g_hostName.c_str(), g_hostLocked ? "  [locked]" : "", coop::net::player_limit::Max());

        // The version warning, over the picker.
        if (!g_conflictSlot.empty()) {
            const sb::SaveInfo* held = SelectedTarget();
            if (!held || held->slot != g_conflictSlot) g_conflictSlot.clear();  // the save went away under the warning
            else {
                ImGui::OpenPopup("Conflict version!###coop_save_conflict");
                ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                                        ImGuiCond_Always, ImVec2(0.5f, 0.5f));
                if (ImGui::BeginPopupModal("Conflict version!###coop_save_conflict", nullptr,
                                           ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
                    ImGui::Text("This save was made in another version of the game.");
                    ImGui::Text("Save: %s", held->version.empty() ? "unknown" : W2A(held->version).c_str());
                    ImGui::Text("Game: %s", W2A(sb::GameVersion()).c_str());
                    ImGui::Spacing();
                    const sb::SaveInfo launch = *held;  // DoHostExisting closes the picker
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

    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    if (!open) Close();
}

}  // namespace ui::host_save_picker
