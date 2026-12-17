// ui/server_browser.cpp -- see ui/server_browser.h.
//
// MULTIPLAYER server browser, rendered as an ImGui modal over VOTV's main menu. Row model ported
// from MTA's CServerListItem (reference/mtasa-blue/Client/core/ServerBrowser/CServerList.h): name,
// players cur/max, version, world, locked. The LIVE feed is coop::session_manager (master GET
// /v1/lobbies via lobby_client); the Connect / Host / Direct-IP controls drive
// coop::session_manager (which announces / joins on a worker thread and queues a coop::net::Config
// the harness boots). No ping column: ping is measured post-connect via GNS, not pre-listed (MTA's
// ASE-UDP per-server query is intentionally dropped) -- we show the lobby's heartbeat age instead.

#include "ui/server_browser.h"

#include "ui/host_save_picker.h"
#include "ui/menu_sfx.h"        // native VOTV button click + rollover sounds
#include "coop/net/master_slots.h"  // the chosen master, which a join goes through
#include "coop/net/protocol.h"  // kDefaultPort
#include "ui/server_browser_filter.h"
#include "l10n/l10n.h"
#include "coop/session/session_manager.h"
#include "coop/config/config.h"   // local-only ini persistence for the name + last direct address
#include "ui/scale.h"
#include "ui/link_format.h"      // LobbyLinkLabel -- the Link column's word
#include "ue_wrap/core/log.h"

#include "imgui.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace ui::server_browser {
namespace {

namespace sm = coop::session_manager;
using Row = coop::net::lobby::LobbyRow;
using ui::scale::S;

std::atomic<bool> g_open{false};
std::atomic<bool> g_justOpened{false};   // Open() -> Render triggers one auto-refresh

// Render-thread-only UI state.
std::vector<Row> g_rows;
// What g_rows were copied at: the fetch generation and the checkboxes. A mismatch with either re-copies and re-filters.
constexpr uint64_t kNoRowsYet = ~uint64_t{0};
uint64_t g_rowsGen = kNoRowsYet;
unsigned g_rowsFilters = 0;
int      g_hiddenRows = 0;   // lobbies the master listed that the checkboxes left out
char     g_hiddenText[96] = {};   // "N hidden", formatted when g_hiddenRows is
// THE SELECTION IS A LOBBY ID, NOT A ROW INDEX.
//
// A row index is read positionally by the footer's Connect, so a lobby appearing or leaving between
// the click and the press shifts every later row and the player joins a server they did not pick.
// Sorting the list at the producer narrows that window without closing it. The native browser
// (`ui/server_browser_rows.h`) keys by id for the same reason; this surface is the permanent
// fallback and holds the same invariant.
std::string g_selectedId;
// Overwritten from `browser.lastdirect` on Open(), so this initialiser is only what the buffer
// holds before the first open. The address itself belongs to coop::net::kDefaultDirectAddr -- do
// not spell a second copy of it here.
char g_directIp[64] = "127.0.0.1:47621";
static_assert(::coop::net::kDefaultPort == 47621, "keep this in step with kDefaultDirectAddr");
char g_hostName[64] = "My VOTV Server";
char g_nick[64] = {};   // local display name; ALWAYS loaded from session_manager on open
                        // (the old "Player" initial was dead -- T7 keeps my-name single-source)
bool g_hostLocked = false;

}  // namespace

void Open() {
    g_open.store(true, std::memory_order_relaxed);
    g_justOpened.store(true, std::memory_order_relaxed);
}
void Close() { g_open.store(false, std::memory_order_relaxed); }
void Toggle(){ g_open.store(!g_open.load(std::memory_order_relaxed), std::memory_order_relaxed); }
bool IsOpen(){ return g_open.load(std::memory_order_relaxed); }

void Render() {
    if (!IsOpen()) return;
    ui::menu_sfx::FrameBegin();  // arm per-frame hover-enter detection for the sfx buttons

    // Auto-refresh once when the browser is opened (so the list isn't stale/empty) + load
    // the current nickname (config default, or whatever the user last set) into the field.
    if (g_justOpened.exchange(false, std::memory_order_relaxed)) {
        g_rowsGen = kNoRowsYet;   // a reopen reads the list afresh
        sm::Refresh();
        std::snprintf(g_nick, sizeof(g_nick), "%s", sm::Nickname().c_str());
        // Restore the last direct-connect address the user typed (persisted locally
        // in multivoid.ini). Falls back to the loopback default on a fresh install.
        std::snprintf(g_directIp, sizeof(g_directIp), "%s",
                      coop::config::ResolveString(coop::config_registry::rows::browser_lastdirect).c_str());
    }
    // Pull the latest fetched rows (cheap copy of a small list; render thread only), and the
    // master they came from, which a join from them goes through.
    // Copied and filtered when a fetch landed or a checkbox moved, not every frame: the list changes with neither.
    {
        namespace F = ui::server_browser_filter;
        const unsigned filters = (F::Hides(F::Filter::Incompatible) ? 1u : 0u) | (F::Hides(F::Filter::Locked) ? 2u : 0u);
        if (g_rowsGen != sm::RowsGeneration() || g_rowsFilters != filters) {
            g_rowsGen = sm::CopyRows(g_rows);
            g_rowsFilters = filters;
            const size_t listed = g_rows.size();
            g_rows.erase(std::remove_if(g_rows.begin(), g_rows.end(), [](const Row& r) { return F::Leaves(r); }),
                         g_rows.end());
            g_hiddenRows = static_cast<int>(listed - g_rows.size());
            // Formatted here, when the count can have changed, not in every frame it is drawn.
            if (g_hiddenRows > 0)
                l10n::Fmt(g_hiddenText, sizeof(g_hiddenText), l10n::T("%d hidden"), g_hiddenRows);
        }
    }
    // Drop a selection whose lobby has left the list: the host quit while the browser
    // was open and there is nothing to connect to. No index clamp is needed or correct.
    if (!g_selectedId.empty()) {
        bool still = false;
        for (const Row& r : g_rows) if (r.lobbyId == g_selectedId) { still = true; break; }
        if (!still) g_selectedId.clear();
    }

    const ImGuiIO& io = ImGui::GetIO();

    // Modal backdrop: dim the whole screen behind the browser so the menu behind reads
    // "slightly darker" the moment MULTIPLAYER is pressed (and restores when the browser
    // closes). This is the coop analogue of the native menu's darken-on-navigate feel --
    // VOTV's native darken is the loadLevel transition fade (fade/fadein + SetRenderOpacity),
    // which opening a browser has no equivalent for, so we supply the dim ourselves. Drawn
    // on the BACKGROUND draw list: it sits UNDER this window but OVER the game/menu.
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), io.DisplaySize,
                                                  IM_COL32(0, 0, 0, 80));

    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(S(780.0f), S(480.0f)), ImGuiCond_Appearing);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, S(8.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(16.0f), S(14.0f)));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.06f, 0.07f, 0.09f, 0.97f));

    bool open = true;
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    const bool visible = ImGui::Begin("MULTIPLAYER###coop_browser", &open, flags);
    // The title-bar X clears `open` DURING Begin(), before the body runs -- so if `open`
    // is already false here, the X was clicked (the in-body "Close" button plays its own
    // click later). Give the X the click sound too (click only, no rollover).
    if (!open) ui::menu_sfx::PlayClick();
    if (visible) {
        // Header.
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.96f, 0.98f, 1.00f, 1.0f));
        ImGui::TextUnformatted("Server browser");
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::TextDisabled("(%s)", sm::DisplayVersion().c_str());
        ImGui::Spacing();

        // Your display name -- sent on Join + shown on your nameplate/scoreboard. Applies
        // to the NEXT Host/Join (persisted in session_manager; wins over the config default).
        ImGui::TextUnformatted("Your name:");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(S(220.0f));
        ImGui::InputText("##nick", g_nick, sizeof(g_nick));
        // Take and persist the name once the user finishes editing (not per-keystroke) so it
        // sticks across relaunches via multivoid.ini's net.nick (the same key boot reads). The
        // store trims and refuses an empty name, so the field shows what it holds: a field
        // emptied with Backspace keeps and persists the last good name.
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            sm::SetNickname(g_nick);
            coop::config::SetValue(coop::config_registry::rows::net_nick, sm::Nickname().c_str());
            strncpy_s(g_nick, sizeof(g_nick), sm::Nickname().c_str(), _TRUNCATE);
        }
        ImGui::Spacing();

        // Host controls row.
        ImGui::SetNextItemWidth(S(220.0f));
        ImGui::InputText("##hostname", g_hostName, sizeof(g_hostName));
        ImGui::SameLine();
        ImGui::Checkbox("Locked", &g_hostLocked);
        ImGui::SameLine();
        if (ui::menu_sfx::Button("Host Game")) {
            // Open the save picker (native loadSlots list + New Game); on confirm it
            // calls HostWithSave -> the harness loads the chosen world then hosts. (The
            // old immediate HostLobby-on-the-current-world path is gone, RULE 2.)
            ui::host_save_picker::Open(g_hostName, g_hostLocked);
        }
        ImGui::SameLine(0.0f, S(24.0f));
        if (ui::menu_sfx::Button("Refresh")) sm::Refresh();

        // Direct-connect row (rung 0 -- works even with the master down).
        ImGui::TextDisabled("Direct connect:");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(S(220.0f));
        // Enter in the address field = Connect.
        const bool ipEnter = ImGui::InputText("##directip", g_directIp, sizeof(g_directIp),
                                              ImGuiInputTextFlags_EnterReturnsTrue);
        // Remember the typed address across relaunches (multivoid.ini browser.lastdirect).
        if (ImGui::IsItemDeactivatedAfterEdit()) coop::config::SetValue(coop::config_registry::rows::browser_lastdirect, g_directIp);
        ImGui::SameLine();
        // Close the browser only if the action was ACCEPTED (good address, not busy) so a
        // rejected click leaves the browser open instead of stranding the user on a clean
        // menu. The loading screen (raised inside ConnectDirect) takes over. (regression B.)
        if (ui::menu_sfx::Button("Connect##direct") || ipEnter) { if (sm::ConnectDirect(g_directIp)) Close(); }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        // Our own announced lobby: SHOWN in the list (so the host can confirm their
        // server is live + visible to clients) but tagged "(your server)" and gated from
        // self-connect -- you can see it, you just can't join yourself.
        const std::string ownLobby = sm::OwnLobbyId();

        // Server table (MTA column model; "Age" replaces MTA's pre-listed ping).
        const float footer = ImGui::GetFrameHeightWithSpacing() * 2.2f;
        const ImGuiTableFlags tflags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                                       ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
                                       ImGuiTableFlags_PadOuterX;
        namespace F = ui::server_browser_filter;
        bool hideIncompatible = F::Hides(F::Filter::Incompatible);
        if (ImGui::Checkbox(l10n::Label(l10n::Tc("server_browser", "Hide incompatible"), "hideIncompatible"), &hideIncompatible))
            F::SetHides(F::Filter::Incompatible, hideIncompatible);
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", F::Explain(F::Filter::Incompatible));
        ImGui::SameLine();
        bool hideLocked = F::Hides(F::Filter::Locked);
        if (ImGui::Checkbox(l10n::Label(l10n::Tc("server_browser", "Hide locked"), "hideLocked"), &hideLocked))
            F::SetHides(F::Filter::Locked, hideLocked);
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", F::Explain(F::Filter::Locked));
        if (g_hiddenRows > 0) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s", g_hiddenText);
        }
        if (ImGui::BeginTable("##serverlist", 7, tflags, ImVec2(0.0f, -footer))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("",        ImGuiTableColumnFlags_WidthFixed, S(22.0f));   // lock
            ImGui::TableSetupColumn("Name",    ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Players", ImGuiTableColumnFlags_WidthFixed, S(70.0f));
            // How the host's players reach it, the master's one word for the row.
            ImGui::TableSetupColumn("Link",    ImGuiTableColumnFlags_WidthFixed, S(54.0f));
            ImGui::TableSetupColumn("Age",     ImGuiTableColumnFlags_WidthFixed, S(54.0f));
            ImGui::TableSetupColumn("World",   ImGuiTableColumnFlags_WidthFixed, S(140.0f));
            ImGui::TableSetupColumn("Version", ImGuiTableColumnFlags_WidthFixed, S(96.0f));
            ImGui::TableHeadersRow();

            for (int i = 0; i < static_cast<int>(g_rows.size()); ++i) {
                const Row& r = g_rows[i];
                const bool isOwn = !ownLobby.empty() && r.lobbyId == ownLobby;
                ImGui::TableNextRow();
                ImGui::PushID(i);

                ImGui::TableSetColumnIndex(0);
                if (isOwn) ImGui::TextColored(ImVec4(0.55f, 0.95f, 0.65f, 1.0f), "*");       // your server
                else if (r.locked) ImGui::TextColored(ImVec4(1.00f, 0.78f, 0.35f, 1.0f), "L");

                ImGui::TableSetColumnIndex(1);
                // Whole row is selectable (spans columns); double-click connects -- EXCEPT
                // your OWN server (you host it: visible here so you know it's up, but not joinable).
                const std::string label = isOwn ? (r.name + "   (your server)") : r.name;
                if (isOwn) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.62f, 0.92f, 0.70f, 1.0f));
                if (ImGui::Selectable(label.c_str(), g_selectedId == r.lobbyId,
                                      ImGuiSelectableFlags_SpanAllColumns |
                                      ImGuiSelectableFlags_AllowDoubleClick)) {
                    g_selectedId = r.lobbyId;
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        if (isOwn) sm::SetHostStatus(l10n::T("That's your own server -- you're hosting it."));
                        else if (r.Full()) sm::SetHostStatus(l10n::T("This server is full."));
                        else if (sm::JoinLobby(coop::net::master_slots::Selected().url, r.lobbyId, r.name, r.proto, r.game, r.gameBuild))
                            Close();
                    }
                }
                if (isOwn) ImGui::PopStyleColor();

                ImGui::TableSetColumnIndex(2);
                ImGui::Text("%d/%d", r.playersCur, r.playersMax);
                ImGui::TableSetColumnIndex(3);
                ImGui::TextUnformatted(ui::link_format::LobbyLinkLabel(r.link));
                ImGui::TableSetColumnIndex(4);
                ImGui::Text("%ds", r.ageSec);
                ImGui::TableSetColumnIndex(5);
                ImGui::TextUnformatted(r.world.c_str());
                ImGui::TableSetColumnIndex(6);
                // Version column = the host's PAIR identity, the game target plus the build number.
                // Amber and (!) when EITHER axis mismatches ours -- the same tiers the Join gate
                // refuses on, so amber ALWAYS means "join will be refused with a popup". Unknown
                // fields (a pre-field host) skip their axis; an empty game falls back to the legacy
                // version tag, where old hosts announced their game version.
                const bool verMismatch =
                    sm::VersionMismatchTier(r.game, r.proto, r.gameBuild) != sm::VersionTier::Compatible;
                std::string verCell = !r.game.empty() ? r.game : r.version;
                if (r.proto > 0) verCell += " b" + std::to_string(r.proto);
                if (verMismatch)
                    ImGui::TextColored(ImVec4(1.00f, 0.78f, 0.35f, 1.0f), "%s (!)",
                                       verCell.c_str());
                else
                    ImGui::TextDisabled("%s", verCell.c_str());

                ImGui::PopID();
            }
            ImGui::EndTable();
        }

        // Footer: selection-aware Connect (join the selected master lobby) + status.
        // The host's OWN selected server shows a disabled "Your server" instead of Connect.
        // Resolved BY ID against the rows this frame is drawing -- the same resolution
        // `server_browser_rows::Selected()` performs, so the two surfaces cannot mean
        // two different things by "the selected server".
        const Row* sel = nullptr;
        if (!g_selectedId.empty())
            for (const Row& r : g_rows) if (r.lobbyId == g_selectedId) { sel = &r; break; }
        const bool selOwn = sel && !ownLobby.empty() && sel->lobbyId == ownLobby;
        const bool selFull = sel && !selOwn && sel->Full();
        const bool canConnect = sel && !selOwn && !selFull;
        if (!canConnect) ImGui::BeginDisabled();
        if (ui::menu_sfx::Button(selOwn ? "Your server" : "Connect", ImVec2(S(120.0f), 0.0f)) && canConnect)
            if (sm::JoinLobby(coop::net::master_slots::Selected().url, sel->lobbyId, sel->name, sel->proto, sel->game, sel->gameBuild))
                Close();
        // A disabled button shows its tooltip only with AllowWhenDisabled; it says why, so a full
        // server's greyed Connect is not a mystery.
        if (selFull && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("This server is full.");
        if (!canConnect) ImGui::EndDisabled();
        ImGui::SameLine();
        if (ui::menu_sfx::Button("Close", ImVec2(S(90.0f), 0.0f))) open = false;
        ImGui::SameLine(0.0f, S(18.0f));
        const std::string status = sm::Status();
        ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.00f, 1.0f), "%s", status.c_str());

        // Host-action result (set by the Host-Game flow). Green = listed, amber =
        // hosting but master unreachable (unlisted), red = hard failure. Empty until
        // a Host action runs. This is the non-silent feedback for "Host did nothing".
        const std::string hostStatus = sm::HostStatus();
        if (!hostStatus.empty()) {
            const bool failed = hostStatus.rfind("Host failed", 0) == 0;
            const bool unlisted = hostStatus.find("not listed") != std::string::npos ||
                                  hostStatus.find("NOT listed") != std::string::npos;
            const ImVec4 col = failed   ? ImVec4(1.00f, 0.45f, 0.40f, 1.0f)
                              : unlisted ? ImVec4(1.00f, 0.80f, 0.35f, 1.0f)
                                         : ImVec4(0.55f, 0.95f, 0.65f, 1.0f);
            ImGui::TextColored(col, "Host: %s", hostStatus.c_str());
        }
    }
    ImGui::End();

    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);

    ui::menu_sfx::FrameEnd();  // re-arm rollover if the pointer left all sfx buttons

    if (!open) Close();  // title-bar X or the Close button
}

}  // namespace ui::server_browser
