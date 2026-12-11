// ui/dev_menu.cpp -- see ui/dev_menu.h.

#include "ui/dev_menu.h"
#include "ui/dev_panes.h"

#include "l10n/l10n.h"

#include "coop/cheats/cheat_request.h"  // ReadClientRights -- the Player tools' cheat subs
#include "coop/dev/dev_gate.h"
#include "coop/dev/f1_search_drill.h"
#include "coop/dev/f1_tour_drill.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "coop/comms/peer_action_feed.h"
#include "coop/player/nameplate.h"
#include "coop/player/nick_color.h"
#include "coop/config/config.h"
#include "coop/content_policy/offer.h"
#include "coop/content_policy/policy.h"
#include "ue_wrap/core/game_thread.h"
#include "ui/fonts.h"
#include "ui/overlay_backend.h"  // Kind() -- the "Graphics API" line
#include "coop/player/roster.h"  // LocalIsHost -- the Administration role gate
#include "ui/admin_panel.h"
#include "ui/world_rules_panel.h"  // F1 > World > Rules (shown to everyone)
#include "ui/net_stats_panel.h"
#include "ui/help_marker.h"
#include "ui/status_label.h"
#include "ui/palette.h"
#include "ui/pane_state.h"
#include "ui/scale.h"
#include "ui/bug_report_pane.h"
#include "ui/cheat_panes.h"
#include "ui/f1_search.h"
#include "ui/server_settings_pane.h"
#include "ui/skins_panel.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "imgui.h"

namespace ui::dev_menu {
namespace {

using ui::scale::S;

// One control in the content pane. `render` draws its own ImGui widget(s) so an
// item can be a button, a checkbox reflecting live state, a slider, etc. `dev`
// hides it unless the dev switch is on.
struct Item { void (*render)(); bool dev; };

// Who a category or a sub is offered to: a ROLE gate, not a dev gate. Any: everyone. HostRole: the host of a live
// session (Administration, the host's switch for its players). Authority: the host or a solo game -- whoever writes
// the world (Host tools). Client: a player in someone else's game (Player tools). ClientCheats: a client whose host
// lets players use the cheat tools. The host's and a solo player's view never holds a client's gate, so the two cheat
// panels are never on screen together.
enum class Gate : uint8_t { Any, HostRole, Authority, Client, ClientCheats };

struct Sub  { const char* name; std::vector<Item> items; bool dev; Gate gate = Gate::Any; };
struct Cat  { const char* name; std::vector<Sub> subs;  bool dev; Gate gate = Gate::Any; };

// What this peer is, read once per frame and asked of every gate.
struct Viewer { bool dev, hostRole, authority, client, clientCheats; };

bool Offered(Gate g, const Viewer& v) {
    switch (g) {
        case Gate::Any: return true;
        case Gate::HostRole: return v.hostRole;
        case Gate::Authority: return v.authority;
        case Gate::Client: return v.client;
        case Gate::ClientCheats: return v.clientCheats;
    }
    return false;
}

bool Offered(const Cat& c, const Viewer& v) { return (!c.dev || v.dev) && Offered(c.gate, v); }
bool Offered(const Sub& sub, const Viewer& v) { return (!sub.dev || v.dev) && Offered(sub.gate, v); }

bool SameViewer(const Viewer& a, const Viewer& b) {
    return a.dev == b.dev && a.hostRole == b.hostRole && a.authority == b.authority && a.client == b.client &&
           a.clientCheats == b.clientCheats;
}

// Skins: the model browser. Its own panel file -- the tiles and the preview cache live in
// ui/skins_panel.cpp; this is just the tree hook.
void RenderSkins() { ui::skins_panel::Render(); }

// Network stats overlay pref + live readout (its own panel file -- ui/net_stats_panel.cpp;
// this is just the tree hook). Non-dev: every player gets the toggle, like Appearance.
void RenderNetStats() { ui::net_stats_panel::RenderMenuPref(); }

// Peer action notifications: show a chat/feed line when another player does a shared
// action everyone should see (first: deleting an email). A LOCAL view preference
// (each peer decides whether IT sees these lines), persisted (multivoid.ini
// ui.chat.peer_actions); the checkbox sets the row and peer_action_feed follows it.
// Rendered locally from the existing wire event -- no extra traffic; see
// coop::peer_action_feed.
void RenderChatPref() {
    bool on = coop::peer_action_feed::Enabled();
    if (ImGui::Checkbox(l10n::Label(l10n::T("Peer action notifications"), "peer_action_notifications"), &on))
        coop::config::SetValue(::coop::config_registry::rows::ui_chat_peer_actions,
                               on ? "1" : "0");
    ui::f1_search::Anchor("peer_action_notifications");
    ImGui::TextDisabled("%s", l10n::T("Show a chat line when another player does a shared action (e.g. deletes an "
                                      "email). Local preference; persists across sessions."));
    bool skins = coop::config::ResolveFlag(::coop::config_registry::rows::ui_chat_skin_changes);
    if (ImGui::Checkbox(l10n::Label(l10n::T("Skin change messages"), "skin_change_messages"), &skins))
        coop::config::SetValue(::coop::config_registry::rows::ui_chat_skin_changes, skins ? "1" : "0");
    ui::f1_search::Anchor("skin_change_messages");
    ImGui::TextDisabled("%s", l10n::T("Show a chat line when another player changes their skin. Local preference; the "
                                      "host can also turn these off for everyone."));
}

const ui::f1_search::Entry kChatSearch[] = {
    {"Interface", "Chat", "peer_action_notifications", L10N_MARK("Peer action notifications"),
     L10N_MARK("Show a chat line when another player does a shared action (e.g. deletes an email). Local preference; "
               "persists across sessions."),
     "chat line message notification feed hide stop spam email deleted"},
    {"Interface", "Chat", "skin_change_messages", L10N_MARK("Skin change messages"),
     L10N_MARK("Show a chat line when another player changes their skin. Local preference; the host can also turn "
               "these off for everyone."),
     "chat line message outfit swap changes look hide stop spam"},
};
const ui::f1_search::Registrar kChatSearchReg(kChatSearch);

// The local player's plate-visibility preference. SYNCED (a live NameplateChange plus the
// Join prefs byte for late joiners) and persisted (multivoid.ini nameplate=).
void RenderNameplatePref() {
    bool on = coop::nameplate::LocalVisible();
    if (ImGui::Checkbox(l10n::Label(l10n::T("Show my nameplate to other players"), "show_my_nameplate_to_other_players"), &on))
        coop::config::SetValue(::coop::config_registry::rows::nameplate, on ? "1" : "0");
    ui::f1_search::Anchor("nameplate");
    ImGui::TextDisabled("%s", l10n::T("Off = other players no longer see the floating name and health bar over your "
                                      "head, including players who join later. Remembered for next time."));

    // The local player's nick COLOUR preference. SYNCED (a live NickColorChange plus the Join
    // colour field for late joiners) and persisted (multivoid.ini nick_color=). Committed on a
    // debounce after the last edit rather than per drag frame, since each commit persists and
    // announces over the wire; the debounce and its reason are at the picker below.
    ImGui::Spacing();
    ImGui::SeparatorText(l10n::Label(l10n::T("Nickname color"), "nickname_color"));
    ui::f1_search::Anchor("nickname_color");
    const uint32_t cur = coop::nick_color::LocalPacked();
    bool custom = coop::nick_color::IsCustom(cur);
    // The picker's WORKING color: re-seeded only when the live pref changes
    // underneath us (boot/ini or a commit), never per frame -- a per-frame
    // reseed would snap the swatch back mid-drag (the pref commits debounced).
    static float    sCol[3] = { 1.f, 1.f, 1.f };
    static uint32_t sSeen = 0xFFFFFFFFu;  // never a valid packed value -> first frame seeds
    static bool     sDirty = false;       // an uncommitted picker edit is pending
    static double   sLastEditAt = 0.0;
    if (!sDirty && cur != sSeen) {
        sSeen = cur;
        if (coop::nick_color::IsCustom(cur)) {
            sCol[0] = coop::nick_color::R(cur) / 255.f;
            sCol[1] = coop::nick_color::G(cur) / 255.f;
            sCol[2] = coop::nick_color::B(cur) / 255.f;
        }
    }
    const auto packWorking = [&] {
        return coop::nick_color::Pack(static_cast<uint8_t>(sCol[0] * 255.f + 0.5f),
                                      static_cast<uint8_t>(sCol[1] * 255.f + 0.5f),
                                      static_cast<uint8_t>(sCol[2] * 255.f + 0.5f));
    };
    if (ImGui::Checkbox(l10n::Label(l10n::T("Custom nickname color"), "custom_nickname_color"), &custom)) {
        sDirty = false;  // the toggle IS the commit
        coop::config::SetValue(::coop::config_registry::rows::nick_color,
                               coop::nick_color::IniTextFor(custom ? packWorking() : 0u).c_str());
    }
    if (coop::nick_color::IsCustom(coop::nick_color::LocalPacked())) {
        ImGui::SetNextItemWidth(S(220.f));
        // Commit DEBOUNCED on the picker's own value-changed signal, because
        // IsItemDeactivatedAfterEdit does not fire reliably on a composite picker and
        // the colour would only apply after re-toggling the checkbox. Every edit
        // re-arms a short timer; ~0.35 s after the last change the pref persists +
        // announces ONCE (no per-drag-frame wire spam).
        if (ImGui::ColorPicker3("##nickcolor", sCol,
                                ImGuiColorEditFlags_PickerHueWheel |
                                    ImGuiColorEditFlags_NoSidePreview |
                                    ImGuiColorEditFlags_NoAlpha)) {
            sDirty = true;
            sLastEditAt = ImGui::GetTime();
        }
        if (sDirty && ImGui::GetTime() - sLastEditAt > 0.35) {
            sDirty = false;
            const uint32_t packed = packWorking();
            sSeen = packed;  // the commit lands async (GT hop); don't re-seed meanwhile
            coop::config::SetValue(::coop::config_registry::rows::nick_color,
                                   coop::nick_color::IniTextFor(packed).c_str());
        }
    }
    ImGui::TextDisabled("%s", l10n::T("Colors your nickname wherever it shows (nameplate, chat, player list) for "
                                      "every other player, including players who join later. Remembered for next time."));
}

const ui::f1_search::Entry kNameplateSearch[] = {
    {"Appearance", "Nameplate", "nameplate", L10N_MARK("Show my nameplate to other players"),
     L10N_MARK("Off = other players no longer see the floating name and health bar over your head, including players "
               "who join later. Remembered for next time."),
     "floating tag name tag over head overhead hide stop health bar"},
    {"Appearance", "Nameplate", "nickname_color", L10N_MARK("Nickname color"),
     L10N_MARK("Colors your nickname wherever it shows (nameplate, chat, player list) for every other player, "
               "including players who join later. Remembered for next time."),
     "name colour green bright custom paint tint nick"},
};
const ui::f1_search::Registrar kNameplateSearchReg(kNameplateSearch);

// Overlay fonts -- GRANULAR per surface: chat, the net-stats widget, the nameplates
// and the menu/panels each pick their OWN family. A combo sets the ui.font.<role> row; the
// render thread applies it and rebuilds the atlas on its next frame.
void RenderFontPref() {
    namespace F = ui::fonts;
    const char* famItems[F::kFamilyCount];
    for (int i = 0; i < F::kFamilyCount; ++i)
        famItems[i] = F::FamilyLabel(static_cast<F::Family>(i));
    ImGui::TextUnformatted(l10n::T("Overlay fonts (per surface):"));
    ui::f1_search::Anchor("fonts");
    for (int r = 0; r < F::kRoleCount; ++r) {
        const auto role = static_cast<F::Role>(r);
        int cur = static_cast<int>(F::RoleFamily(role));
        ImGui::PushID(r);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.f);
        if (ImGui::Combo(l10n::Label(F::RoleLabel(role), "font_role"), &cur, famItems, F::kFamilyCount))
            coop::config::SetValue(coop::config_registry::FontRoleRow(static_cast<size_t>(r)),
                                   F::FamilyToken(static_cast<F::Family>(cur)));
        ImGui::PopID();
    }
    ImGui::TextDisabled("%s", l10n::T("Each part of the menu picks its own font; the change shows at once."));
    ImGui::TextDisabled("%s", l10n::T("Fixedsys (VOTV) is the game's terminal pixel font; JetBrains and Cascadia are "
                                      "monospace; Roboto is proportional."));

    // UI size: a multiplier on top of the resolution factor. Applied on slider
    // RELEASE, not per drag frame -- each apply re-bakes the font atlas (a
    // one-frame ~100 ms hitch).
    ImGui::Spacing();
    ImGui::SeparatorText(l10n::Label(l10n::T("UI size"), "ui_size"));
    ui::f1_search::Anchor("ui_size");
    // sPending is the handle while it is dragged; sSeen is the applied value it last mirrored. The
    // render thread applies the row on its next frame, so the slider follows the applied value.
    static float sPending = ui::scale::UserScale();
    static float sSeen = -1.f;      // never a valid scale -> the first frame syncs
    ImGui::SetNextItemWidth(S(260.f));
    ImGui::SliderFloat("##uiscale", &sPending, ui::scale::UserScaleMin(),
                       ui::scale::UserScaleMax(), "%.2fx");
    if (!ImGui::IsItemActive() && ui::scale::UserScale() != sSeen)
        sPending = sSeen = ui::scale::UserScale();
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        const auto& scaleRow = *::coop::config_registry::rows::ui_scale.row;
        if (sPending < static_cast<float>(scaleRow.lo)) sPending = static_cast<float>(scaleRow.lo);
        if (sPending > static_cast<float>(scaleRow.hi)) sPending = static_cast<float>(scaleRow.hi);
        char v[16];
        std::snprintf(v, sizeof(v), "%.2f", sPending);
        coop::config::SetValue(::coop::config_registry::rows::ui_scale, v);
    }
    ImGui::SameLine();
    ui::help_marker::HelpMarker(l10n::T("Scales the whole overlay (menus, chat, nameplates) on top of the automatic "
                                        "resolution scale. Applies when you release the slider."));
    ImGui::TextDisabled("%s", l10n::T("Everything scales with the screen automatically; this is your extra zoom."));
}

const ui::f1_search::Entry kFontSearch[] = {
    {"Interface", "Text and size", "fonts", L10N_MARK("Overlay fonts (per surface):"),
     L10N_MARK("Each part of the menu picks its own font; the change shows at once."),
     "font typeface text style letters family pixel roboto cascadia jetbrains fixedsys chat menu nameplate"},
    {"Interface", "Text and size", "ui_size", L10N_MARK("UI size"),
     L10N_MARK("Scales the whole overlay (menus, chat, nameplates) on top of the automatic resolution scale. Applies "
               "when you release the slider."),
     "text size bigger larger tiny small zoom scale readable writing menus magnify"},
};
const ui::f1_search::Registrar kFontSearchReg(kFontSearch);

// F1 > Custom content: this client's own say over the custom content a host offers (content.custom, live), the way back
// to the window about the server it is in, and the remembered servers. A local preference: the host serves its own
// content whatever it says.
void RenderContentPref() {
    namespace CP = coop::content_policy;
    struct Choice { const char* token; const char* label; const char* id; };
    // In Mode order: Ask, All, Cached, Off.
    static const Choice kChoices[] = {
        {"ask", L10N_MARK("Ask me when I join a server"), "content_mode_ask"},
        {"all", L10N_MARK("Download and show"), "content_mode_all"},
        {"cached", L10N_MARK("Show only what I already have"), "content_mode_cached"},
        {"off", L10N_MARK("Don't show custom content"), "content_mode_off"},
    };
    const CP::Mode mode = CP::CurrentMode();
    const char* shown = mode == CP::Mode::Closed ? l10n::T("The saved value cannot be read -- pick one")
                                                 : l10n::T(kChoices[static_cast<size_t>(mode)].label);
    if (ImGui::BeginCombo(l10n::Label(l10n::T("Custom content"), "custom_content_mode"), shown)) {
        for (size_t i = 0; i < sizeof(kChoices) / sizeof(kChoices[0]); ++i) {
            const bool current = mode != CP::Mode::Closed && i == static_cast<size_t>(mode);
            // Choosing the value already in force sets nothing: a set notifies every subscriber, changed or not.
            if (ImGui::Selectable(l10n::Label(l10n::T(kChoices[i].label), kChoices[i].id), current) && !current)
                coop::config::SetValue(::coop::config_registry::rows::content_custom, kChoices[i].token);
        }
        ImGui::EndCombo();
    }
    // The combo, closed: a result is clicked with the combo shut, and an open one is not what an anchor lands on.
    ui::f1_search::Anchor("custom_content_mode");
    ImGui::SameLine();
    ui::help_marker::HelpMarker(l10n::T("Pictures and printed models a server's host made. Ask: a window on joining "
                                        "lists what the server offers, by kind; nothing downloads before you choose. "
                                        "The host sees its own content whatever this says."));
    ImGui::Spacing();

    const bool asking = CP::Asking();
    ImGui::BeginDisabled(!asking);
    if (ImGui::Button(l10n::Label(l10n::T("Custom content from this server..."), "custom_content_reopen")))
        ue_wrap::game_thread::Post([] { CP::offer::Reopen(); });
    ImGui::EndDisabled();
    ui::f1_search::Anchor("custom_content_reopen");
    if (!asking)
        ImGui::TextDisabled("%s", l10n::T("Available while you are in someone else's game and the setting is \"Ask me\"."));
    ImGui::Spacing();

    static bool confirming = false;
    if (!confirming) {
        if (ImGui::Button(l10n::Label(l10n::T("Forget remembered servers"), "custom_content_forget"))) confirming = true;
        ui::f1_search::Anchor("custom_content_forget");
    } else {
        ImGui::TextUnformatted(l10n::T("Forget every server you answered for? You will be asked again on each."));
        if (ImGui::Button(l10n::Label(l10n::T("Yes, forget them"), "custom_content_forget_yes"))) {
            ue_wrap::game_thread::Post([] { CP::ForgetRemembered(); });
            confirming = false;
        }
        ImGui::SameLine();
        if (ImGui::Button(l10n::Label(l10n::T("Keep them"), "custom_content_forget_no"))) confirming = false;
    }
}

const ui::f1_search::Entry kContentSearch[] = {
    {"Custom content", "From servers", "custom_content_mode", L10N_MARK("Custom content"),
     L10N_MARK("Pictures and printed models a server's host made. Ask: a window on joining lists what the server "
               "offers, by kind; nothing downloads before you choose. The host sees its own content whatever this says."),
     "download pictures models 3d printed images host made server owner allow block decide files"},
    {"Custom content", "From servers", "custom_content_reopen", L10N_MARK("Custom content from this server..."),
     L10N_MARK("Available while you are in someone else's game and the setting is \"Ask me\"."),
     "window offer list reopen again pictures models"},
    {"Custom content", "From servers", "custom_content_forget", L10N_MARK("Forget remembered servers"), nullptr,
     "answers ask again reset remembered servers"},
};
const ui::f1_search::Registrar kContentSearchReg(kContentSearch);

// F1 > Administration > Players (host-role-gated; ui/admin_panel owns the pane).
void RenderAdminPlayers() { ui::admin_panel::Render(); }

// F1 > World > Rules (non-dev, non-host -- shown to EVERYONE; ui/world_rules_panel
// owns the pane: the rules in force on this peer, laid out as the game's own pane).
void RenderWorldRules() { ui::world_rules_panel::Render(); }

// ---- the strict nested taxonomy (refined as features land) -------------------
// A player entry's name is marked for translation and shown translated (the drawer's Name below); a
// developer entry's name stays English. Either way the name itself is the selection key RequestSelect
// compares and the widget's id, so neither ever depends on the language.
// Organized by who uses it and then by the GAME'S OWN DOMAINS: Host tools (the host's cheats: items, economy,
// events, entities, the world) ; Player tools (a client's own tools, and the same cheats when the host allows them) ;
// World (the rules in force) ; Network ; Administration ; Appearance ; Interface ; Report a bug (the bug-report form) ; and the
// developer's diagnostics under Diagnostics (dev only) -- there is no catch-all category, per the folder-concept rule. Network's
// Session is the one empty (dev-only) sub.
const std::vector<Cat>& Tree() {
    static const std::vector<Cat> kTree = {
        // The host's tools (and a solo player's): the panes that write the shared world. Not a dev category: the host
        // sees it with no switch. A client never sees this category.
        { L10N_MARK("Host tools"), {
            { L10N_MARK("Items"),     { { &ui::cheat_panes::RenderItems, false } }, false },
            { L10N_MARK("Economy"),   { { &ui::cheat_panes::RenderEconomy, false } }, false },
            { L10N_MARK("Events"),    { { &ui::cheat_panes::RenderEvents, false } }, false },
            { L10N_MARK("Entities"),  { { &ui::cheat_panes::RenderEntities, false } }, false },
            { L10N_MARK("Time and weather"), { { &ui::cheat_panes::RenderWorld, false } }, false },
            { L10N_MARK("Myself"),    { { &ui::cheat_panes::RenderMyself, false } }, false },
        }, false, Gate::Authority },
        // A client's tools: its own body and the local tools the host grants always; the same Items, Economy and
        // Events panes as the host's when the host lets players use cheats (each use is a request the host runs).
        { L10N_MARK("Player tools"), {
            { L10N_MARK("Myself"),    { { &ui::cheat_panes::RenderMyself, false } }, false },
            { L10N_MARK("Items"),     { { &ui::cheat_panes::RenderItems, false } }, false, Gate::ClientCheats },
            { L10N_MARK("Economy"),   { { &ui::cheat_panes::RenderEconomy, false } }, false, Gate::ClientCheats },
            { L10N_MARK("Events"),    { { &ui::cheat_panes::RenderEvents, false } }, false, Gate::ClientCheats },
        }, false, Gate::Client },
        { L10N_MARK("World"), {
            // Rules is for EVERYONE (host+clients+solo): a read-only view of the world rules this peer runs under
            // (mainGameInstance.gameRules) + gamemode.
            { L10N_MARK("Rules"),    { { &RenderWorldRules, false } }, false },
        }, false },
        { L10N_MARK("Network"), {
            // Stats is for EVERYONE (the overlay toggle + live session readout);
            // Session stays a dev placeholder, hidden for regular players.
            { L10N_MARK("Stats"),    { { &RenderNetStats, false } }, false },
            { "Session",  {}, true },
        }, false },
        { L10N_MARK("Administration"), {
            // HOST-role-gated (not dev): online/offline/banned player admin.
            { L10N_MARK("Players"), { { &RenderAdminPlayers, false } }, false, Gate::HostRole },
            { L10N_MARK("Server settings"), { { &ui::server_settings_pane::Render, false } }, false, Gate::HostRole },
        }, false, Gate::HostRole },
        { L10N_MARK("Appearance"), {
            { L10N_MARK("Skins"),     { { &RenderSkins, false } }, false },
            { L10N_MARK("Nameplate"), { { &RenderNameplatePref, false } }, false },
        }, false },
        { L10N_MARK("Interface"), {
            { L10N_MARK("Chat"),          { { &RenderChatPref, false } }, false },
            { L10N_MARK("Text and size"), { { &RenderFontPref, false } }, false },
        }, false },
        { L10N_MARK("Custom content"), {
            { L10N_MARK("From servers"), { { &RenderContentPref, false } }, false },
        }, false },
        { L10N_MARK("Report a bug"), {
            { L10N_MARK("Report"), { { &ui::bug_report_pane::Render, false } }, false },
        }, false },
        // The developer's diagnostics: hidden unless the dev keys are on, and last, so the pages a player uses come
        // first. A developer sub inside a player category is last in its category (Network's Session).
        { "Diagnostics", {
            { "Vitals", { { &ui::dev_panes::RenderStaminaLow, true } }, true },
            { "HUD",    { { &ui::dev_panes::RenderObjectOverlay, true }, { &ui::dev_panes::RenderRagdollBones, true } }, true },
        }, true },
    };
    return kTree;
}

const Cat* g_selCat = nullptr;
const Sub* g_selSub = nullptr;

// A pane asked for by name (RequestSelect), taken by the next Render. The names are written before
// the flag, and read only after it is seen set.
std::string       g_wantCat, g_wantSub;
std::atomic<bool> g_wantSelect{false};
// The pane the render thread last drew, as ONE value -- (category index + 1) << 16 | (sub index + 1),
// 0 before any -- stored after the pane's draw, so a reader on another thread that sees it knows that
// frame's text was looked up.
std::atomic<uint32_t> g_drawn{0};

// The panes the last frame's viewer is offered, for OfferedPanes. Render thread only. Rebuilt when the viewer
// changes (a role change, not every frame); the developer's own entries are left out of it.
std::vector<PaneRef> g_offered;
Viewer               g_offeredFor{};
bool                 g_offeredValid = false;
unsigned             g_offeredGen = 0;   // changes with g_offered: the search's cached rows are only good for one

void RefreshOffered(const Viewer& v, const std::vector<Cat>& tree) {
    if (g_offeredValid && SameViewer(v, g_offeredFor)) return;
    ++g_offeredGen;
    g_offered.clear();
    for (const auto& cat : tree) {
        if (cat.dev || !Offered(cat, v)) continue;
        for (const auto& sub : cat.subs)
            if (!sub.dev && Offered(sub, v)) g_offered.push_back({cat.name, sub.name});
    }
    g_offeredFor = v;
    g_offeredValid = true;
}

// What the tree shows for an entry: a player entry translated, a developer entry as it is, with "(dev)" after it,
// so the word carries the mark and the violet only repeats it (palette kDevText).
const char* Name(const char* name, bool dev) {
    if (!dev) return l10n::T(name);
    // Two buffers in turn: the content header asks for a category's and a sub's name in one call.
    static thread_local char buf[2][96];
    static thread_local int next = 0;
    char* out = buf[next];
    next ^= 1;
    std::snprintf(out, sizeof(buf[0]), "%s (dev)", name);
    return out;
}

// The line a developer tool's controls sit under: the word, in violet, and why a player never sees it.
void DevToolLine() {
    ui::status_label::StatusLabel(ui::status_label::Status::Dev, "Developer tool");
    ImGui::SameLine();
    ui::help_marker::HelpMarker("Shown because the dev keys are on (the devkeys setting in multivoid.ini). A player "
                                "never sees it: it is for testing the mod, and it may change the game in ways normal "
                                "play does not.");
}

// The tree: category bars with their subs under them.
void DrawNavTree(const std::vector<Cat>& tree, const Viewer& viewer) {
    bool firstCat = true;
    for (const auto& cat : tree) {
        if (!Offered(cat, viewer)) continue;
        if (!firstCat) ImGui::Spacing();
        firstCat = false;
        ImGui::PushStyleColor(ImGuiCol_Header,        cat.dev ? ui::palette::kDevBar : ui::palette::kNavBar);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, cat.dev ? ui::palette::kDevBarHover : ui::palette::kNavBarHover);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive,  cat.dev ? ui::palette::kDevBarActive : ui::palette::kNavBarActive);
        ImGui::PushStyleColor(ImGuiCol_Text,          cat.dev ? ui::palette::kDevText : ui::palette::kAccentText);
        ImGui::PushID(&cat);   // two entries may share a name (a category and a sub), never an id
        const bool open = ImGui::TreeNodeEx(l10n::Label(Name(cat.name, cat.dev), cat.name),
            ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_DefaultOpen |
            ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen);
        ImGui::PopID();
        ImGui::PopStyleColor(4);
        if (!open) continue;
        ImGui::Indent(S(14.0f));
        for (const auto& sub : cat.subs) {
            if (!Offered(sub, viewer)) continue;
            const bool selected = (g_selSub == &sub);
            ImGui::PushID(&sub);
            const bool devEntry = sub.dev || cat.dev;
            if (devEntry) ImGui::PushStyleColor(ImGuiCol_Text, ui::palette::kDevText);
            if (ImGui::Selectable(l10n::Label(Name(sub.name, sub.dev), sub.name), selected)) {
                g_selCat = &cat;
                g_selSub = &sub;
            }
            if (devEntry) ImGui::PopStyleColor();
            ImGui::PopID();
        }
        ImGui::Unindent(S(14.0f));
    }
}

// Dev switch, read ONCE at boot by Init() (off the render thread). devMode=false
// -> only non-dev (Appearance) shows; the menu itself is always available.
bool g_devMode = false;

// The window's size and place. A size authored with S() is a snapshot of the scale at that instant, and the scale
// moves after the first frame (the viewport settles, the UI size slider), so the window is refitted whenever the
// scale or the display changes, and never otherwise: a window the player moves or resizes is left alone.
// A window the player has not resized is refitted to its default: the authored size times the scale, or a share of
// the display when that is bigger (the authored pixels are 1080p ones, and a smaller display must not shrink the
// window below what it showed before the refit existed). A window the player resized keeps its proportion to the
// scale. Either size is clamped into the usable rectangle: a margin on every side and the top clear of the game's
// hotbar row. The place moves only when the clamp moves it. Render thread only.
constexpr float kFirstPos = 60.0f;       // ImGui's own place for a new window
constexpr float kDisplayShare = 0.80f;   // the default window's share of the display, each way
constexpr float kHotbarShare = 0.075f;   // the top of the display the hotbar row takes
ImVec2 g_winPos(kFirstPos, kFirstPos);
ImVec2 g_winSize(0.0f, 0.0f);
ImVec2 g_setSize(0.0f, 0.0f);            // what the last refit made the window, as Begin returned it
ImVec2 g_fitDisplay(0.0f, 0.0f);
float  g_fitScale = 0.0f;                // 0 = never fitted: the first use
bool   g_userSized = false;              // the player resized it since the last refit
bool   g_justFit = false;                // the refit was this frame: Begin's size is the one to remember

void PlaceWindow() {
    const ImVec2 display = ImGui::GetIO().DisplaySize;
    const float scale = ui::scale::Ui();
    const float margin = S(8.f);
    const ImVec2 lo(margin, std::max(margin, display.y * kHotbarShare));
    const ImVec2 hi(display.x - margin, display.y - margin);
    const ImVec2 room(std::max(hi.x - lo.x, 1.0f), std::max(hi.y - lo.y, 1.0f));
    // The minimum yields to a display smaller than it, so the window never exceeds what is on screen.
    const ImVec2 minSize(std::min(S(720.f), room.x), std::min(S(320.f), room.y));
    ImGui::SetNextWindowSizeConstraints(minSize, room);
    if (g_fitScale == scale && g_fitDisplay.x == display.x && g_fitDisplay.y == display.y) return;
    ImVec2 size(std::max(S(820.f), display.x * kDisplayShare), std::max(S(460.f), display.y * kDisplayShare));
    if (g_userSized && g_fitScale > 0.0f)
        size = ImVec2(g_winSize.x * scale / g_fitScale, g_winSize.y * scale / g_fitScale);
    size.x = std::clamp(size.x, minSize.x, room.x);
    size.y = std::clamp(size.y, minSize.y, room.y);
    const ImVec2 pos(std::clamp(g_winPos.x, lo.x, hi.x - size.x), std::clamp(g_winPos.y, lo.y, hi.y - size.y));
    ImGui::SetNextWindowSize(size, ImGuiCond_Always);
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    g_fitScale = scale;
    g_fitDisplay = display;
    g_userSized = false;
    g_justFit = true;
}

// After Begin: what the window is now, for the next refit to start from, and whether the player resized it.
void NoteWindow() {
    g_winPos = ImGui::GetWindowPos();
    g_winSize = ImGui::GetWindowSize();
    if (g_justFit) {
        g_setSize = g_winSize;
        g_justFit = false;
    } else if (std::fabs(g_winSize.x - g_setSize.x) > 1.5f || std::fabs(g_winSize.y - g_setSize.y) > 1.5f) {
        g_userSized = true;
    }
}

}  // namespace

void Init() {
    // Dev items show only when the dev switch is on AND the master isn't killed --
    // [dev] enabled=0 forces every dev feature off (this replaces the per-module
    // MasterEnabled() checks the migrated dev modules used to do in their Init).
    g_devMode = ::coop::config::MasterEnabled() &&
                ::coop::config::ResolveFlag(::coop::config_registry::rows::devkeys);
}

bool DevMode() {
    // The dev switch (this machine's own) AND something to show: host authority, or a local grant
    // from the host. Render-thread safe.
    return g_devMode &&
           (::coop::dev_gate::Allowed() || ::coop::session::local_grants::AnyDevLocal());
}

bool DrawnSelection(const char* category, const char* sub) {
    const uint32_t v = g_drawn.load(std::memory_order_acquire);
    if (v == 0 || !category || !sub) return false;
    const auto& tree = Tree();
    const uint32_t c = (v >> 16) - 1, s = (v & 0xFFFF) - 1;
    return c < tree.size() && s < tree[c].subs.size() && std::strcmp(tree[c].name, category) == 0 &&
           std::strcmp(tree[c].subs[s].name, sub) == 0;
}

void RequestSelect(const char* category, const char* sub) {
    if (!category || !sub || g_wantSelect.load(std::memory_order_acquire)) return;
    g_wantCat = category;
    g_wantSub = sub;
    g_drawn.store(0, std::memory_order_release);   // DrawnSelection waits for a draw after this
    g_wantSelect.store(true, std::memory_order_release);
}

void OfferedPanes(std::vector<PaneRef>& out) { out = g_offered; }

void Render() {
    const bool devMode = DevMode();
    const bool authority = ::coop::dev_gate::Allowed();   // the host or a solo game (lock-free, render-thread safe)
    // The cheat settings, read once for the frame and handed to the panes: a client reads the host's switch and its own
    // right; the host's pane reads the switch only in a hosted session (solo has no such pane, and its read is a file's).
    ui::cheat_panes::CheatFrame cheats;
    const bool hostRole = coop::roster::LocalIsHost();
    if (!authority) {
        const auto rights = ::coop::cheats::ReadClientRights();
        cheats.hostAllows = rights.hostAllows;
        cheats.mayCheat = rights.Open();
    } else if (hostRole) {
        cheats.hostAllows = ::coop::cheats::PlayersMayCheat();
    }
    ui::cheat_panes::SetCheatFrame(cheats);
    const Viewer viewer{devMode, hostRole, authority, !authority, cheats.mayCheat};
    const auto& tree = Tree();
    RefreshOffered(viewer, tree);

    if (g_wantSelect.exchange(false, std::memory_order_acq_rel)) {
        for (const auto& cat : tree) {
            if (g_wantCat != cat.name || !Offered(cat, viewer)) continue;
            for (const auto& sub : cat.subs) {
                if (g_wantSub != sub.name || !Offered(sub, viewer)) continue;
                g_selCat = &cat;
                g_selSub = &sub;
            }
        }
    }

    // A gated selection must not linger after the role drops (session stop, becoming a client, the host turning the
    // cheats off): reset the pane back to the picker.
    if (g_selCat && (!Offered(*g_selCat, viewer) || (g_selSub && !Offered(*g_selSub, viewer)))) {
        g_selCat = nullptr;
        g_selSub = nullptr;
    }

    PlaceWindow();
    const bool windowOpen = ImGui::Begin("VOTV Coop  -  Menu (F1)", nullptr, ImGuiWindowFlags_NoCollapse);
    NoteWindow();
    if (!windowOpen) {
        ImGui::End();
        return;
    }

    // Left: nav tree. A major category renders as a FRAMED, accent-coloured section
    // bar (solid slate frame + light-blue label + taller row) so it clearly outranks
    // its plain, indented sub-category items below. NoTreePushOnOpen -> we own the
    // child indent explicitly (no TreePop bookkeeping).
    // The search box heads the column; while it holds text its results stand in for the tree.
    ImGui::BeginChild("##nav", ImVec2(S(185.f), 0), ImGuiChildFlags_Borders);
    if (ui::f1_search::DrawBox()) {
        ImGui::Spacing();
        ui::f1_search::DrawResults(g_offered, g_offeredGen);
    } else {
        ImGui::Spacing();
        const Sub* const before = g_selSub;
        DrawNavTree(tree, viewer);
        if (g_selSub != before) ui::f1_search::Cancel();   // a manual choice drops an anchor a result had armed
    }
    ImGui::EndChild();

    ImGui::SameLine();

    // Right: the selected subcategory's controls.
    // The pane's text wraps to the pane instead of running past its edge, and a row of controls wider than the pane
    // scrolls sideways: a line of this pane is never cut off with no way to read it.
    ImGui::BeginChild("##content", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar);
    const char* drawnCat = nullptr;
    const char* drawnSub = nullptr;
    if (g_selCat && g_selSub) {
        ImGui::TextDisabled("%s  >  %s", Name(g_selCat->name, g_selCat->dev), Name(g_selSub->name, g_selSub->dev));
        ImGui::Separator();
        int shown = 0;
        ImGui::PushTextWrapPos(0.0f);
        // A developer page says so at its top; a developer control inside a player page gets the same line above the
        // first one, set apart by a separator.
        const bool devPage = g_selCat->dev || g_selSub->dev;
        if (devPage) DevToolLine();
        bool devLineDrawn = devPage;
        for (const auto& it : g_selSub->items) {
            if (it.dev && !devMode) continue;
            if (it.dev && !devLineDrawn && it.render) {
                if (shown > 0) ImGui::Separator();
                DevToolLine();
                devLineDrawn = true;
            }
            if (it.render) { it.render(); ++shown; }
        }
        ImGui::PopTextWrapPos();
        if (shown == 0)
            ui::pane_state::PaneState(ui::pane_state::PaneKind::Empty, l10n::T("This page has no controls yet."), nullptr);
        if (::coop::dev::f1_tour_drill::Armed())
            ::coop::dev::f1_tour_drill::NotePaneDrawn(ImGui::GetScrollMaxX(), ImGui::GetFrameHeight());
        const uint32_t cat = static_cast<uint32_t>(g_selCat - tree.data());
        const uint32_t sub = static_cast<uint32_t>(g_selSub - g_selCat->subs.data());
        g_drawn.store(((cat + 1) << 16) | (sub + 1), std::memory_order_release);
        drawnCat = g_selCat->name;
        drawnSub = g_selSub->name;
    } else {
        ImGui::TextDisabled("%s", l10n::T("Select a category on the left."));
        // Which graphics API this session is running on (the overlay knows
        // because it renders through it). Answers "why does X look/behave
        // different for me" without asking the user to dig through logs.
        {
            // The menu draws only once the overlay is up, after a seam selected the RHI.
            const char* rhi = ui::overlay_backend::Kind();
            char line[256];
            l10n::Fmt(line, sizeof(line), l10n::T("Graphics API: %s"), rhi ? rhi : "?");
            ImGui::Spacing();
            ImGui::TextDisabled("%s", line);
        }
        if (!devMode) {
            ImGui::Spacing();
            if (g_devMode && !::coop::dev_gate::Allowed())
                ImGui::TextWrapped("%s", l10n::T("As a client you see only what the host allows you."));
            else
                ImGui::TextWrapped("%s", l10n::T("Developer tools are hidden. They are meant for people working on the mod."));
        }
    }
    ImGui::EndChild();

    ImGui::End();
    ui::f1_search::EndFrame(drawnCat, drawnSub);
    ::coop::dev::f1_tour_drill::Tick();
    ::coop::dev::f1_search_drill::Tick();
}

}  // namespace ui::dev_menu
