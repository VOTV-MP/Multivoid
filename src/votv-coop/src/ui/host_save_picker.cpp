// ui/host_save_picker.cpp -- see ui/host_save_picker.h.

#include "ui/host_save_picker.h"

#include "ui/server_browser.h"
#include "coop/session/join_progress.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/ice_policy.h"   // the relay setting, for the Open port notice
#include "coop/net/protocol.h"   // kDefaultPort -- was reaching it only transitively
#include "coop/session/host_mode.h"
#include "coop/net/player_limit.h"   // Max: the limit the picker shows beside the lobby name
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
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
uint64_t g_seenRev = ~0ull;  // the scan revision g_saves was copied at; ~0 forces a copy on open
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
// relay automatically otherwise; nothing to configure), 1 = OPEN PORT (LanDirect UDP
// listen; needs the port forwarded, and friends join through Join by IP or the
// browser). Two states, and there is no third: "LAN only" was never a transport of
// its own. AUTOMATIC is ALWAYS listed -- the master is a relay game's only
// rendezvous, so a hidden AUTOMATIC game is unjoinable (hide it in-game through
// the scoreboard once friends are in). g_hideDirect is the OPEN PORT-only "don't list
// me" toggle; friends can still use Join by IP.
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
// Whether the Open port notice about Always use the relay shows: the setting is an ini read, so
// it is read when the mode changes, not on every drawn frame (the native page reads it the same way).
int  g_noticeFor = -1;
bool g_relayNotice = false;

// The slot handed to the hosting boot is narrowed one char per wchar (world_boot widens it back the same way, "ASCII"),
// so it stays ASCII (non-ASCII -> '?'); a name for the screen goes through W2U.
std::string W2A(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

// A save's or backup's name for ImGui: UTF-8, so a non-ASCII save name reads as typed instead of as '?'.
std::string W2U(const std::wstring& w) { return coop::text::ToUtf8(w); }

// What "Host selected" hosts: the selected backup when one is chosen, else the selected main save.
const sb::SaveInfo* SelectedTarget() {
    if (g_selected < 0 || g_selected >= static_cast<int>(g_saves.size())) return nullptr;
    const sb::SaveInfo& parent = g_saves[static_cast<size_t>(g_selected)];
    if (g_selectedBackup >= 0 && g_selectedBackup < static_cast<int>(parent.backups.size()))
        return &parent.backups[static_cast<size_t>(g_selectedBackup)];
    return &parent;
}

// A save or backup by slot name, over the mains and their backups: the version warning holds its save by name, since the
// list re-sorts under an open window.
const sb::SaveInfo* FindBySlot(const std::wstring& slot) {
    for (const sb::SaveInfo& s : g_saves) {
        if (s.slot == slot) return &s;
        for (const sb::SaveInfo& b : s.backups)
            if (b.slot == slot) return &b;
    }
    return nullptr;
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
    const std::string label = W2U(info.displayName.empty() ? info.slot : info.displayName);
    // Raise the host-boot cover only if the host action is ACCEPTED -- it hides the menu
    // so the user can't wander into the browser and connect to their own lobby while the
    // world loads, and gives "Starting your server -- loading <world>" feedback.
    // DriveHostBootIfPending Reset()s it on session-start/failure; if HostWithSave is
    // rejected (busy, or this build starts no session) there is no pending boot to Reset, so we
    // must NOT raise it.
    coop::net::Refusal refused;
    if (!sm::HostWithSave(c, g_hostName, g_hostLocked, HostPassword(),
                          HostModeFromPicker(), &refused)) {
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
    // Story: the modes the game offers are read off its mode screen's buttons (ui/host_window_newgame), a read of
    // engine widgets that only the game thread may make, and this window is drawn on the render thread with no menu in
    // hand. Hosting an EXISTING save of any mode works, and the joiner then comes up in it.
    c.mode = ue_wrap::game_mode::kStory;
    // A brand-new game's load is the SLOWEST host boot (the save isn't loadable for tens
    // of seconds), so the no-feedback window was the worst here -- this is exactly where
    // the user self-joined. Cover the menu the instant the action is accepted.
    coop::net::Refusal refused;
    if (!sm::HostWithSave(c, g_hostName, g_hostLocked, HostPassword(),
                          HostModeFromPicker(), &refused)) {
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
    g_seenRev = ~0ull;
    g_conflictSlot.clear();
    // RESOLVED ON OPEN, NEVER IN Render(). `ResolveInt` reaches `ReadIniValue`, which
    // takes a global mutex and OPENS AND LINE-SCANS multivoid.ini -- and `Render()` is
    // an ImGui draw, so reading it there is file I/O every frame the window is up. The
    // port cannot change while this window is open, so once is enough -- the same
    // contract `RefreshAsync` states on the line below.
    g_directPort = coop::config::ResolveInt(coop::config_registry::rows::net_port);
    g_noticeFor = -1;   // the next Open port draw reads the relay setting afresh
    g_open.store(true, std::memory_order_relaxed);
    sb::RefreshAsync();  // on-open scan (per the RefreshAsync contract: not per-frame)
}

void Close() { g_open.store(false, std::memory_order_relaxed); }
bool IsOpen() { return g_open.load(std::memory_order_relaxed); }

void Render() {
    if (!IsOpen()) return;
    // The list is copied only when a scan has landed since the last copy, not on every frame the window is up.
    if (sb::Revision() != g_seenRev) {
        g_seenRev = sb::CopySaves(g_saves);
        if (g_selected >= static_cast<int>(g_saves.size())) {
            g_selected = -1;
            g_selectedBackup = -1;
        }
        if (g_selected >= 0 &&
            g_selectedBackup >= static_cast<int>(g_saves[static_cast<size_t>(g_selected)].backups.size())) {
            g_selectedBackup = -1;
        }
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
    if (ImGui::Begin(l10n::Label(l10n::T("Host Game  -  choose a world"), "coop_save_picker"), &open, flags)) {
        ImGui::TextUnformatted(l10n::T("Pick a save to host, or start a New Game:"));
        ImGui::SameLine();
        if (ImGui::SmallButton(l10n::Label(l10n::T("Refresh"), "refresh"))) sb::RefreshAsync();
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
            ImGui::TableSetupColumn(l10n::Label(l10n::T("Name"), "name"), ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn(l10n::Label(l10n::T("Mode"), "mode"), ImGuiTableColumnFlags_WidthFixed, S(80.0f));
            ImGui::TableSetupColumn(l10n::Label(l10n::T("Day"), "day"), ImGuiTableColumnFlags_WidthFixed, S(50.0f));
            ImGui::TableSetupColumn(l10n::Label(l10n::T("Health"), "health"), ImGuiTableColumnFlags_WidthFixed, S(64.0f));
            ImGui::TableSetupColumn(l10n::Label(l10n::T("Version"), "version"), ImGuiTableColumnFlags_WidthFixed, S(70.0f));
            ImGui::TableSetupColumn(l10n::Label(l10n::T("Backups"), "backups"), ImGuiTableColumnFlags_WidthFixed, S(64.0f));
            ImGui::TableHeadersRow();

            for (int i = 0; i < static_cast<int>(g_saves.size()); ++i) {
                const sb::SaveInfo& s = g_saves[i];
                ImGui::TableNextRow();
                ImGui::PushID(i);

                ImGui::TableSetColumnIndex(0);
                const std::string disp = W2U(s.displayName.empty() ? s.slot : s.displayName);
                if (ImGui::Selectable(disp.c_str(), g_selected == i && g_selectedBackup == -1,
                                      ImGuiSelectableFlags_SpanAllColumns |
                                      ImGuiSelectableFlags_AllowDoubleClick)) {
                    // Any click on a save row selects the save itself, and only then does its row show lit: one row is lit, the one the footer hosts.
                    g_selected = i;
                    g_selectedBackup = -1;
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) AskOrHostExisting(s);
                }
                ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(W2U(s.modeLabel).c_str());
                ImGui::TableSetColumnIndex(2); ImGui::Text("%d", s.day);
                ImGui::TableSetColumnIndex(3); ImGui::Text("%.0f/%.0f", s.health, s.maxHealth);
                ImGui::TableSetColumnIndex(4);
                if (s.versionConflict) ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "%s",
                                                          s.version.empty() ? l10n::T("unk!") : W2U(s.version).c_str());
                else                   ImGui::TextDisabled("%s", W2U(s.version).c_str());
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
                // What "Host selected save" hosts, laid out as the native window's details panel does.
                if (const sb::SaveInfo* target = SelectedTarget()) {
                    char line[200];
                    ImGui::TextColored(ImVec4(1.0f, 0.486f, 0.0f, 1.0f), "%s", l10n::T("SAVE DETAILS"));
                    ImGui::TextUnformatted(W2U(target->displayName.empty() ? target->slot : target->displayName).c_str());
                    l10n::Fmt(line, sizeof(line), l10n::T("Mode: %1$s  |  Day %2$d"),
                              W2U(target->modeLabel).c_str(), target->day);
                    ImGui::TextUnformatted(line);
                    l10n::Fmt(line, sizeof(line), l10n::T("Points: %1$d  |  HP: %2$.0f/%3$.0f"), target->points,
                              target->health, target->maxHealth);
                    ImGui::TextUnformatted(line);
                    l10n::Fmt(line, sizeof(line), l10n::T("Version: %s"),
                              target->version.empty() ? l10n::T("unk!") : W2U(target->version).c_str());
                    if (target->versionConflict) ImGui::TextColored(ImVec4(1.0f, 0.25f, 0.25f, 1.0f), "%s", line);
                    else                         ImGui::TextDisabled("%s", line);
                    ImGui::Separator();
                }
                ImGui::TextUnformatted(l10n::T("BACKUPS"));
                char count[64];
                const unsigned long long n = parent.backups.size();
                l10n::Fmt(count, sizeof(count), l10n::Tn("%llu backup for this save", "%llu backups for this save", n), n);
                ImGui::TextDisabled("%s", count);
                // The rows are the game's folder: the main row and its backups sorted together by date (FolderRows),
                // the main row marked [MAIN] as its slot menu marks it (uicomp_saveSlot::upd). An orphan backup is a
                // folder of its own row, which is no main and is not marked.
                char row[256];
                for (const sb::SaveInfo* r : sb::FolderRows(parent)) {
                    const bool isMain = r == &parent;
                    const int idx = isMain ? -1 : static_cast<int>(r - parent.backups.data());
                    const std::string name = W2U(r->displayName.empty() ? r->slot : r->displayName);
                    l10n::Fmt(row, sizeof(row),
                              isMain && !parent.isBackup ? l10n::T("%1$s [MAIN]  (day %2$d, %3$d pts)")
                                                         : l10n::T("%1$s  (day %2$d, %3$d pts)"),
                              name.c_str(), r->day, r->points);
                    ImGui::PushID(idx);
                    if (ImGui::Selectable(row, g_selectedBackup == idx, ImGuiSelectableFlags_AllowDoubleClick)) {
                        g_selectedBackup = idx;
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) AskOrHostExisting(*r);
                    }
                    ImGui::PopID();
                }
            } else {
                ImGui::TextDisabled("%s", l10n::T("Select a save to see its backups."));
            }
        }
        ImGui::EndChild();

        // New Game (Story) row.
        ImGui::Separator();
        ImGui::TextUnformatted(l10n::T("New Game (Story):"));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(S(220.0f));
        // Enter in the name field = the primary action: a text field with one obvious
        // action submits on Enter.
        const bool nameEnter = ImGui::InputTextWithHint(
            "##newname", l10n::T("save name"), g_newName, sizeof(g_newName),
            ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        const bool canNew = g_newName[0] != '\0';
        if (!canNew) ImGui::BeginDisabled();
        if (ImGui::Button(l10n::Label(l10n::T("New Game & Host"), "new_host")) || (nameEnter && canNew)) DoHostNew();
        if (!canNew) ImGui::EndDisabled();
        ImGui::TextDisabled("%s", l10n::T("Other modes: use the native host window, which reads the game's own mode buttons."));

        // Connection type + visibility. Plain labels, with the technical depth in the hint
        // lines. TURN is deliberately NOT a choice: it is the automatic fallback inside
        // AUTOMATIC's ICE.
        ImGui::Separator();
        ImGui::TextUnformatted(l10n::T("How friends reach you:"));
        ImGui::SameLine();
        // Two, not three -- "LAN only" was never a third transport. See
        // coop/session/host_mode.h; the fallback surface tracks the native one so a player
        // who switches between them is not offered a different set of choices.
        if (ImGui::RadioButton(l10n::Label(l10n::T("AUTOMATIC  (recommended)"), "conn_auto"), g_connMode == 0)) g_connMode = 0;
        ImGui::SameLine();
        if (ImGui::RadioButton(l10n::Label(l10n::T("OPEN PORT  (you forward a port)"), "conn_direct"), g_connMode == 1)) g_connMode = 1;
        if (g_connMode == 1) {
            // THE PORT IS RESOLVED, NOT SPELLED. A literal here would be right for a default
            // install and a lie for anyone who set net.port -- and it is the number the player
            // is about to type into a router. From the ON-OPEN cache, not a live resolve: see
            // Open().
            char portLine[160];
            l10n::Fmt(portLine, sizeof(portLine), l10n::T("Requires UDP port %ld forwarded to this PC. Friends join from"),
                      g_directPort);
            ImGui::TextDisabled("%s", portLine);
            ImGui::TextDisabled("%s", l10n::T("the server list or Join by IP. Not sure? Use Automatic."));
            ImGui::TextDisabled("%s", l10n::T("Friends on your own network can join with no forwarding at all."));
            if (g_noticeFor != g_connMode) {
                g_noticeFor = g_connMode;
                g_relayNotice = coop::net::ResolveIcePolicy().relayOnly;
            }
            if (g_relayNotice)
                ImGui::TextDisabled("%s", l10n::T("Open port shows your address to the players who join, "
                                                  "even with Always use the relay."));
            ImGui::Checkbox(l10n::Label(l10n::T("Hide from the server list (friends use Join by IP)"), "hide_direct"),
                            &g_hideDirect);
            if (g_hideDirect)
                ImGui::TextDisabled("%s", l10n::T("Hidden: nothing is sent to the server list at any point."));
        } else {
            ImGui::TextDisabled("%s", l10n::T("No setup: the server list introduces you."));
        }

        // Footer: Host the selected save / Cancel + the lobby params.
        ImGui::Separator();
        const sb::SaveInfo* target = SelectedTarget();
        if (!target) ImGui::BeginDisabled();
        if (ImGui::Button(l10n::Label(l10n::T("Host selected save"), "host_selected"), ImVec2(S(170.0f), 0.0f)) && target)
            AskOrHostExisting(*target);
        if (!target) ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button(l10n::Label(l10n::T("Cancel"), "cancel"), ImVec2(S(90.0f), 0.0f))) open = false;
        ImGui::SameLine(0.0f, S(18.0f));
        char lobbyLine[200];
        l10n::Fmt(lobbyLine, sizeof(lobbyLine), l10n::T("Lobby: %1$s%2$s  (max %3$d)"), g_hostName.c_str(),
                  g_hostLocked ? l10n::T("  [locked]") : "", coop::net::player_limit::Max());
        ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.00f, 1.0f), "%s", lobbyLine);

        // The version warning, over the picker.
        if (!g_conflictSlot.empty()) {
            const sb::SaveInfo* held = FindBySlot(g_conflictSlot);
            if (!held) g_conflictSlot.clear();  // the save went away under the warning
            else {
                const l10n::Label popup(l10n::T("Conflict version!"), "coop_save_conflict");
                ImGui::OpenPopup(popup);
                ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                                        ImGuiCond_Always, ImVec2(0.5f, 0.5f));
                if (ImGui::BeginPopupModal(popup, nullptr,
                                           ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
                    char line[160];
                    ImGui::TextUnformatted(l10n::T("This save was made in another version of the game."));
                    l10n::Fmt(line, sizeof(line), l10n::T("Save: %s"),
                              held->version.empty() ? l10n::T("unknown") : W2U(held->version).c_str());
                    ImGui::TextUnformatted(line);
                    l10n::Fmt(line, sizeof(line), l10n::T("Game: %s"), W2U(sb::GameVersion()).c_str());
                    ImGui::TextUnformatted(line);
                    ImGui::Spacing();
                    const sb::SaveInfo launch = *held;  // DoHostExisting closes the picker
                    if (ImGui::Button(l10n::Label(l10n::T("Launch anyways"), "conflict_launch"), ImVec2(S(150.0f), 0.0f))) {
                        g_conflictSlot.clear();
                        ImGui::CloseCurrentPopup();
                        DoHostExisting(launch);
                    }
                    ImGui::SameLine();
                    if (ImGui::Button(l10n::Label(l10n::T("Return"), "conflict_return"), ImVec2(S(100.0f), 0.0f))) {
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
