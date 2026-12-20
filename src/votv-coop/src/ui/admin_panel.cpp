// ui/admin_panel.cpp -- see ui/admin_panel.h.

#include "ui/admin_panel.h"

#include "l10n/l10n.h"

#include "coop/commands/command_sync.h"
#include "coop/dev/restore_vitals.h"
#include "coop/session/teleport_client.h"
#include "coop/moderation/ban_list.h"
#include "coop/moderation/seen_players.h"
#include "ui/f1_search.h"
#include "ui/palette.h"
#include "ui/scale.h"

#include "imgui.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace ui::admin_panel {
namespace {

using ui::scale::S;

// Snapshots refreshed at ~2 Hz while the pane is open (render thread; the
// snapshot getters are any-thread, but re-copying vectors every frame is
// pointless churn for file-backed lists that change on admin clicks).
double                                    g_lastRefresh = -1.0;
std::vector<coop::seen_players::Entry>    g_seen;
// The records of g_seen that are not seated, rebuilt with it: the Offline list's clipper runs over
// this vector, so every index it hands out draws exactly one row.
std::vector<coop::seen_players::Entry>    g_offline;
std::vector<coop::ban_list::Entry>        g_bans;
// The ids in g_bans, rebuilt with it so a row asks "already banned?" with one lookup. The views
// point into g_bans and live exactly as long as that snapshot.
std::unordered_set<std::string_view>      g_banIds;

// Pending ban confirmation (render-thread only): g_banId[0] != 0 means one awaits its confirm.
//
// The proved player id is the load-bearing capture. The modal takes a typed reason, so it stays
// open for as long as the admin types, and peer slots recycle -- targeting the slot alone let a
// permanent ban land on the successor. The id names the PERSON, seated or not; the ban command
// resolves it when the line runs, and bans nobody if no one holds it.
char g_banId[33] = {};
char g_banNick[coop::text::kNickBufBytes] = {};
char g_banReason[96] = {};
// The modal's "Also refuse their address" box; set again each time the modal opens.
bool g_banByAddress = true;

void RefreshSnapshots() {
    const double now = ImGui::GetTime();
    if (g_lastRefresh >= 0.0 && now - g_lastRefresh < 0.5) return;
    g_lastRefresh = now;
    coop::seen_players::GetSnapshot(g_seen);
    g_offline.clear();
    for (const auto& e : g_seen) {
        if (!e.online) g_offline.push_back(e);  // connected players live on the Players page
    }
    coop::ban_list::GetSnapshot(g_bans);
    g_banIds.clear();
    for (const auto& b : g_bans) g_banIds.insert(std::string_view(b.id));
}

void FormatUnix(long long unixTime, char* out, size_t outLen) {
    if (unixTime <= 0) { std::snprintf(out, outLen, "--"); return; }
    const time_t t = static_cast<time_t>(unixTime);
    tm local{};
    if (localtime_s(&local, &t) != 0) { std::snprintf(out, outLen, "--"); return; }
    std::snprintf(out, outLen, "%04d-%02d-%02d %02d:%02d",
                  local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                  local.tm_hour, local.tm_min);
}

void SectionHeader(const char* label, const char* anchor) {
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Text, ui::palette::kAccentText);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ui::f1_search::Anchor(anchor);
    ImGui::Separator();
}

// What the search finds here. The actions on a player who is connected live on the pause menu's Players page.
const ui::f1_search::Entry kSearch[] = {
    {"Administration", "Players", "restore_all", L10N_MARK("Restore everyone's vitals"), nullptr,
     "refill heal needs hunger food sleep tired starving exhausted everybody all players top up"},
    {"Administration", "Players", "tp_clients", L10N_MARK("Teleport everyone to me"), nullptr,
     "bring players summon gather call clients here far away friend everybody"},
    {"Administration", "Players", "players_offline", L10N_MARK_C("f1", "Ban..."), nullptr,
     "griefer griefing permanent forever get rid remove block player", "f1"},
    {"Administration", "Players", "players_offline", L10N_MARK("Offline (seen before)"), nullptr,
     "ban past players left gone registry griefer who ever joined"},
    {"Administration", "Players", "players_banned", L10N_MARK_C("f1", "Unban"), nullptr,
     "forgive allow back banned list remove ban let in", "f1"},
};
const ui::f1_search::Registrar kSearchReg(kSearch);

void OpenBanFor(const char* id, const char* nick) {
    std::snprintf(g_banId, sizeof(g_banId), "%s", id);
    std::snprintf(g_banNick, sizeof(g_banNick), "%s", nick ? nick : "");
    g_banReason[0] = '\0';
    g_banByAddress = true;
}

// A player's id on hover over its nick: how the host finds the name a permission file is stored
// under.
void IdTooltip(const char* id) {
    if (id[0] == '\0' || !ImGui::IsItemHovered()) return;
    char tip[256];
    l10n::Fmt(tip, sizeof(tip), l10n::T("Player id %s"), id);
    ImGui::SetTooltip("%s", tip);
}

void RenderOfflineSection() {
    SectionHeader(l10n::T("Offline (seen before)"), "players_offline");
    if (ImGui::BeginTable("##admin_offline", 3,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX)) {
        ImGui::TableSetupColumn(l10n::Label(l10n::T("Player"), "player"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(l10n::Label(l10n::T("Last seen"), "last_seen"), ImGuiTableColumnFlags_WidthFixed, S(130.f));
        ImGui::TableSetupColumn(l10n::Label(l10n::T("Actions"), "actions"), ImGuiTableColumnFlags_WidthFixed, S(90.f));
        ImGui::TableHeadersRow();
        // Only the rows in view are drawn: the registry grows with every player who ever joined.
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(g_offline.size()));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto& e = g_offline[static_cast<size_t>(i)];
                ImGui::TableNextRow();
                ImGui::PushID(e.guid);
                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(e.nick[0] ? e.nick : l10n::T("(no nick)"));
                IdTooltip(e.guid);
                ImGui::TableSetColumnIndex(1);
                char when[24];
                FormatUnix(e.lastSeenUnix, when, sizeof(when));
                ImGui::TextDisabled("%s", when);
                ImGui::TableSetColumnIndex(2);
                const bool alreadyBanned = g_banIds.count(std::string_view(e.guid)) != 0;
                if (alreadyBanned) {
                    ImGui::TextDisabled("%s", l10n::T("banned"));
                } else {
                    ImGui::PushStyleColor(ImGuiCol_Text, ui::palette::kErrorText);
                    if (ImGui::SmallButton(l10n::Label(l10n::Tc("f1", "Ban..."), "ban_"))) OpenBanFor(e.guid, e.nick);
                    ImGui::PopStyleColor();
                }
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
    if (g_seen.empty()) ImGui::TextDisabled("%s", l10n::T("Nobody in the registry yet (players are recorded when they join)."));
    else if (g_offline.empty()) ImGui::TextDisabled("%s", l10n::T("Everyone in the registry is online."));
}

void RenderBannedSection() {
    SectionHeader(l10n::T("Banned"), "players_banned");
    if (coop::ban_list::IsReadOnly())
        ImGui::TextDisabled("%s", l10n::T("The ban file has entries this version cannot read, so bans made now last until the "
                                          "server stops. See the log."));
    if (ImGui::BeginTable("##admin_banned", 5,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_PadOuterX)) {
        ImGui::TableSetupColumn(l10n::Label(l10n::T("Player"), "player"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn(l10n::Label(l10n::T("ID"), "id"), ImGuiTableColumnFlags_WidthFixed, S(110.f));
        ImGui::TableSetupColumn(l10n::Label(l10n::T("When"), "when"), ImGuiTableColumnFlags_WidthFixed, S(130.f));
        ImGui::TableSetupColumn(l10n::Label(l10n::T("Reason"), "reason"), ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##act", ImGuiTableColumnFlags_WidthFixed, S(70.f));
        ImGui::TableHeadersRow();
        // Only the rows in view are drawn: a client granted the offline ban can grow this list.
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(g_bans.size()));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                const auto& b = g_bans[static_cast<size_t>(i)];
                ImGui::TableNextRow();
                ImGui::PushID(b.id);
                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                ImGui::TextUnformatted(b.nick[0] ? b.nick : l10n::T("(no nick)"));
                ImGui::TableSetColumnIndex(1);
                ImGui::TextDisabled("%.8s", b.id);
                if (ImGui::IsItemHovered()) {
                    char tip[256];
                    // deslop: allow hard-wrap -- a two-line structured tooltip: the id, then the address
                    l10n::Fmt(tip, sizeof(tip), l10n::T("Player id %1$s\nAddress %2$s"), b.id,
                              b.address[0] ? b.address : l10n::T("not blocked"));
                    ImGui::SetTooltip("%s", tip);
                }
                ImGui::TableSetColumnIndex(2);
                char when[24];
                FormatUnix(b.bannedUnix, when, sizeof(when));
                ImGui::TextDisabled("%s", when);
                ImGui::TableSetColumnIndex(3);
                ImGui::TextDisabled("%s", b.reason[0] ? b.reason : "--");
                ImGui::TableSetColumnIndex(4);
                if (ImGui::SmallButton(l10n::Label(l10n::Tc("f1", "Unban"), "unban"))) {
                    coop::command_sync::Submit(std::string("unban ") + b.id);
                    g_lastRefresh = -1.0;  // the row drops at the next refresh after the posted command ran
                }
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
    if (g_bans.empty()) ImGui::TextDisabled("%s", l10n::T("No banned players."));
}

void RenderBanModal() {
    const bool pending = g_banId[0] != '\0';
    // One title for the open, the test and the modal: the text is translated, the id never is.
    const l10n::Label title(l10n::T("Ban player"), "admin");
    if (pending && !ImGui::IsPopupOpen(title))
        ImGui::OpenPopup(title);
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal(title, nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        char heading[256];
        l10n::Fmt(heading, sizeof(heading), l10n::T("Permanently ban %s?"),
                  g_banNick[0] ? g_banNick : l10n::T("this player"));
        ImGui::TextUnformatted(heading);
        ImGui::TextDisabled("%s", l10n::T("Refused whenever they rejoin."));
        ImGui::Spacing();
        ImGui::SetNextItemWidth(S(320.f));
        ImGui::InputTextWithHint("##banreason", l10n::T("reason (shown in the Banned list)"),
                                 g_banReason, sizeof(g_banReason));
        ImGui::Checkbox(l10n::Label(l10n::T("Also refuse their address"), "also_refuse_their_address"),
                        &g_banByAddress);
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s", l10n::T("Also refuses anyone connecting from the same address -- people who share "
                                            "their router or their provider's address are refused too. It only works on "
                                            "a player who is not relayed; a relayed player is refused by their "
                                            "identity alone."));
        ImGui::Spacing();
        if (ImGui::Button(l10n::Label(l10n::Tc("f1", "Ban"), "ban"), ImVec2(S(110.f), 0))) {
            // The reason is the raw remainder of the line, never quoted; none typed, the ban
            // command stores "banned by host".
            std::string line = std::string(g_banByAddress ? "ban " : "banid ") + g_banId;
            if (g_banReason[0]) line += std::string(" ") + g_banReason;
            coop::command_sync::Submit(std::move(line));
            g_banId[0] = '\0';
            g_lastRefresh = -1.0;  // pull the new ban row promptly
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button(l10n::Label(l10n::Tc("f1", "Cancel"), "cancel"), ImVec2(S(110.f), 0))) {
            g_banId[0] = '\0';
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

}  // namespace

void Render() {

    RefreshSnapshots();

    ImGui::TextDisabled("%s", l10n::T("Host administration. Bans follow the player and survive restarts; the registry "
                                      "remembers every player who ever joined this host."));
    // What acts on every player at once: the host's own switches, moved here from the World pane.
    if (ImGui::Button(l10n::Label(l10n::T("Restore everyone's vitals"), "restore_all"))) coop::dev::restore_vitals::Restore();
    ui::f1_search::Anchor("restore_all");
    ImGui::SameLine();
    if (ImGui::Button(l10n::Label(l10n::T("Teleport everyone to me"), "tp_clients")))
        coop::teleport_client::TeleportClientsToHost();
    ui::f1_search::Anchor("tp_clients");

    RenderOfflineSection();
    RenderBannedSection();
    RenderBanModal();
}

}  // namespace ui::admin_panel
