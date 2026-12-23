// ui/pause_players/pause_players_right.cpp -- the Players page's row for the host's answer about one player: may that
// player use the Sandbox menu and the cheats. See ui/pause_players/pause_players.h.
//
// Shown to the host alone, for another player whose id is proved, while cheats are on or the game is a Sandbox one (the
// Settings page's own rule, ui::mod_settings::CheatRowShown). The button shows the host's own entry on the player
// -- "As in Settings" with none, "Allowed", "Not allowed" -- and, when what the player holds differs from what that
// entry would give (a group, a wildcard, a bound or temporary entry, an unreadable permission file), what is in force:
// "(now: allowed)" or "(now: not allowed)". A press writes the next entry through the permission command a person types
// (/mv user ... permission set | unset), so it is stored and logged the same way; the page's reply line says the outcome
// in words, and a refusal as the command words it.

#include "ui/pause_players/pause_players.h"

#include "coop/cheats/cheat_rights.h"
#include "coop/cheats/world_cheats.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config_registry.h"
#include "coop/permissions/grants_core.h"
#include "coop/permissions/permission_host.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/pause_players/pause_players_cache.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ui/pause_players/pause_players_state.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace ui::pause_players::detail {
namespace {

namespace CR = coop::cheats::rights;
namespace G  = coop::permissions::grants;
namespace NS = ui::native_screen;
namespace NR = ui::native_screen_rows;
namespace M  = ui::pause_players::model;
namespace P  = ue_wrap::profile;
namespace U  = ue_wrap::umg;
namespace WC = ue_wrap::widget_click;

struct Widgets {
    void* box = nullptr;
    void* button = nullptr;
};
Widgets g_w;
int      g_heldVis = -1;
int      g_heldText = -1;         // the button's text as TextKey names it
uint64_t g_paintedRevision = 0;   // the permission model's count the row was last painted from
uint32_t g_paintedMoves = 0;      // and the count of the setting's and the world's mode's changes

// The button holds the longest answer with its "(now: ...)" whole; the details column is 600 wide.
constexpr float kButtonW = 320.f;

// What the button says beyond the entry: nothing, or what the player holds where that differs from the entry's own.
enum class Now : uint8_t { AsShown, Allowed, NotAllowed };

Now NowOf(const CR::PlayerRight& r) {
    if (r.inForce.sandboxMenu == r.ofEntry.sandboxMenu && r.inForce.cheats == r.ofEntry.cheats) return Now::AsShown;
    return (r.inForce.sandboxMenu || r.inForce.cheats) ? Now::Allowed : Now::NotAllowed;
}

int TextKey(const CR::PlayerRight& r) { return static_cast<int>(r.entry) * 3 + static_cast<int>(NowOf(r)); }

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

const char* AnswerText(G::OwnAnswer a) {
    switch (a) {
    case G::OwnAnswer::Allowed: return l10n::T("Allowed");
    case G::OwnAnswer::Denied:  return l10n::T("Not allowed");
    default:                    return l10n::T("As in Settings");
    }
}

std::wstring ButtonText(const CR::PlayerRight& r) {
    const char* const entry = AnswerText(r.entry);
    const Now now = NowOf(r);
    if (now == Now::AsShown) return Wide(entry);
    char line[192];
    const int n = now == Now::Allowed ? l10n::Fmt(line, sizeof(line), l10n::T("%s (now: allowed)"), entry)
                                      : l10n::Fmt(line, sizeof(line), l10n::T("%s (now: not allowed)"), entry);
    return Wide(n < 0 ? entry : line);
}

// The picked row the host may answer for, with his answer as it stands; null for any other.
const M::Entry* Target(CR::PlayerRight& right) {
    const M::Entry* e = M::ByPlayerNo(M::PickedNo());
    if (!e || e->synthetic || e->isLocal || !M::ViewerIsHost()) return nullptr;
    return CR::ReadPlayerRight(e->slot, right) ? e : nullptr;
}

// The press whose command is on its way: the player, and the entry it asks for.
struct Pressed {
    unsigned short playerNo = 0;
    G::OwnAnswer want = G::OwnAnswer::Unset;
};
Pressed g_pressed;

// The command's answer to that press. The entry is read, not the line: it holds what was asked for, or the line says why not.
void OnAnswer(std::string_view line) {
    const M::Entry* e = M::ByPlayerNo(g_pressed.playerNo);
    CR::PlayerRight right;
    if (!e || !CR::ReadPlayerRight(e->slot, right) || right.entry != g_pressed.want) {
        ShowReply(Wide(std::string(line).c_str()));
        return;
    }
    char said[256];
    const char* const nick = e->nick.c_str();
    int n = -1;
    switch (right.entry) {
    case G::OwnAnswer::Allowed: n = l10n::Fmt(said, sizeof(said), l10n::T("You let %s use the Sandbox menu and cheats."), nick); break;
    case G::OwnAnswer::Denied:  n = l10n::Fmt(said, sizeof(said), l10n::T("You do not let %s use the Sandbox menu and cheats."), nick); break;
    default:                    n = l10n::Fmt(said, sizeof(said), l10n::T("Your setting for players' cheats now decides for %s."), nick); break;
    }
    ShowReply(n < 0 ? std::wstring() : Wide(said));
}

void OnClicked(void*, void*) {
    if (dev::Red("right")) return;   // the drill's red: the press writes nothing
    if (!page_state::PageShown()) return;
    CR::PlayerRight right;
    const M::Entry* e = Target(right);
    if (!e) return;
    const std::string head = "mv user #" + std::to_string(e->playerNo) + " permission ";
    const std::string node = G::kProjected[static_cast<size_t>(G::Projected::Cheats)].node;
    // As in Settings -> Allowed -> Not allowed -> As in Settings.
    std::string line;
    G::OwnAnswer want = G::OwnAnswer::Unset;
    if (right.entry == G::OwnAnswer::Unset) {
        want = G::OwnAnswer::Allowed;
        line = head + "set " + node + " true";
    } else if (right.entry == G::OwnAnswer::Allowed) {
        want = G::OwnAnswer::Denied;
        line = head + "set " + node + " false";
    } else {
        line = head + "unset " + node;
    }
    g_pressed = Pressed{e->playerNo, want};
    ShowReply(L"");
    coop::command_sync::Submit(std::move(line), dev::Red("rightsaid") ? nullptr : &OnAnswer);
}

}  // namespace

bool BuildRightRow(void* column) {
    g_w = Widgets{};
    g_heldVis = g_heldText = -1;
    g_paintedRevision = 0;
    g_paintedMoves = 0;
    void* const frame = NS::AddFramedBox(column, NS::RowBg(), 2.f);
    void* const hb = frame ? NS::Spawn(L"HorizontalBox", frame) : nullptr;
    if (!hb) return false;
    if (void* s = U::AddChild(frame, hb)) {
        U::SetSlotAlign(s, P::off::UOverlaySlot_HAlign, P::off::UOverlaySlot_VAlign, NS::kFill, NS::kCenter);
        NS::SetSlotPadding(s, P::off::UOverlaySlot_Padding, 8.f, 4.f, 8.f, 4.f);
    }
    if (void* s = U::AddChild(column, frame)) NS::SetSlotPadding(s, P::off::UVerticalBoxSlot_Padding, 0.f, 0.f, 0.f, 2.f);
    if (!NS::AddText(hb, Wide(l10n::T("Sandbox menu and cheats")).c_str(), 12, NS::Text(), NS::kJustLeft, 1.f))
        return false;
    NR::Row row;
    row.controls = hb;
    g_w.button = NR::BuildValueButton(row, Wide(AnswerText(G::OwnAnswer::Unset)).c_str(), kButtonW);
    if (!g_w.button || !WC::BindClicked(g_w.button, &OnClicked)) {
        UE_LOGE("pause_players: the row for a player's cheats right did not build or bind");
        return false;
    }
    g_w.box = frame;
    return true;
}

void RightRefresh() {
    if (!g_w.box) return;
    g_paintedRevision = coop::permissions::host::Revision();
    g_paintedMoves = CR::Moves();
    CR::PlayerRight right;
    // With cheats off the row stands only where the Settings page keeps it: in a Sandbox game, for the Sandbox menu.
    const bool shown = Target(right) != nullptr &&
                       ui::mod_settings::CheatRowShown(coop::config_registry::rows::net_allow_player_cheats.row,
                                                       coop::cheats::world_cheats::On());
    cache::PutVisible(g_w.box, g_heldVis, shown ? 0 : 1);
    if (!shown || g_heldText == TextKey(right)) return;
    NR::SetValueText(g_w.button, ButtonText(right).c_str());
    g_heldText = TextKey(right);
}

void RightFollow() {
    if (g_w.box && M::ViewerIsHost() &&
        (coop::permissions::host::Revision() != g_paintedRevision || CR::Moves() != g_paintedMoves))
        RightRefresh();
}

void* RightButtonNow() { return g_w.box && g_heldVis == 0 ? g_w.button : nullptr; }

std::wstring RightAnswerNow(G::OwnAnswer answer) { return Wide(AnswerText(answer)); }

std::wstring RightLabelNow() {
    std::wstring out;
    if (void* t = g_w.button ? NR::ValueTextBlock(g_w.button) : nullptr)
        ui::mod_settings::calls::GetText(t, L"TextBlock", L"GetText", out);
    return out;
}

void ForgetRightRow() {
    if (g_w.button) WC::Unbind(g_w.button);
    g_w = Widgets{};
    g_heldVis = g_heldText = -1;
    g_paintedRevision = 0;
    g_paintedMoves = 0;
}

}  // namespace ui::pause_players::detail
