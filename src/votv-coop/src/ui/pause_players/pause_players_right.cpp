// ui/pause_players/pause_players_right.cpp -- the Players page's row for the host's answer about one player: may that
// player use the Sandbox menu and the cheats. See ui/pause_players/pause_players.h.
//
// Shown to the host alone, for another player whose id is proved. The button shows the host's own entry on the player
// -- "As in Settings" with none, "Allowed", "Not allowed" -- and a press writes the next one through the permission
// command a person types (/mv user ... permission set | unset), so it is stored, logged and told the same way.

#include "ui/pause_players/pause_players.h"

#include "coop/cheats/cheat_rights.h"
#include "coop/commands/command_sync.h"
#include "coop/permissions/grants_core.h"
#include "coop/permissions/permission_host.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ui/native_screen_rows.h"
#include "ui/pause_players/pause_players_cache.h"
#include "ui/pause_players/pause_players_model.h"
#include "ui/pause_players/pause_players_state.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <cstdint>
#include <string>

namespace ui::pause_players::detail {
namespace {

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
int      g_heldAnswer = -1;
uint64_t g_paintedRevision = 0;   // the permission model's count the row was last painted from

std::wstring Wide(const char* utf8) { return coop::text::FromUtf8Lossy(utf8); }

const char* AnswerText(G::OwnAnswer a) {
    switch (a) {
    case G::OwnAnswer::Allowed: return l10n::T("Allowed");
    case G::OwnAnswer::Denied:  return l10n::T("Not allowed");
    default:                    return l10n::T("As in Settings");
    }
}

// The picked row the host may answer for, with his answer as it stands; null for any other.
const M::Entry* Target(G::OwnAnswer& answer) {
    const M::Entry* e = M::ByPlayerNo(M::PickedNo());
    if (!e || e->synthetic || e->isLocal || !M::ViewerIsHost()) return nullptr;
    return coop::cheats::rights::ReadPlayerEntry(e->slot, answer) ? e : nullptr;
}

void OnClicked(void*, void*) {
    if (!page_state::PageShown()) return;
    G::OwnAnswer answer = G::OwnAnswer::Unset;
    const M::Entry* e = Target(answer);
    if (!e) return;
    const std::string head = "mv user #" + std::to_string(e->playerNo) + " permission ";
    const std::string node = G::kProjected[static_cast<size_t>(G::Projected::Cheats)].node;
    // As in Settings -> Allowed -> Not allowed -> As in Settings.
    if (answer == G::OwnAnswer::Unset) coop::command_sync::Submit(head + "set " + node + " true");
    else if (answer == G::OwnAnswer::Allowed) coop::command_sync::Submit(head + "set " + node + " false");
    else coop::command_sync::Submit(head + "unset " + node);
}

}  // namespace

bool BuildRightRow(void* column) {
    g_w = Widgets{};
    g_heldVis = g_heldAnswer = -1;
    g_paintedRevision = 0;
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
    g_w.button = NR::BuildValueButton(row, Wide(AnswerText(G::OwnAnswer::Unset)).c_str());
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
    G::OwnAnswer answer = G::OwnAnswer::Unset;
    const bool shown = Target(answer) != nullptr;
    cache::PutVisible(g_w.box, g_heldVis, shown ? 0 : 1);
    if (!shown || g_heldAnswer == static_cast<int>(answer)) return;
    NR::SetValueText(g_w.button, Wide(AnswerText(answer)).c_str());
    g_heldAnswer = static_cast<int>(answer);
}

void RightFollow() {
    if (g_w.box && M::ViewerIsHost() && coop::permissions::host::Revision() != g_paintedRevision) RightRefresh();
}

void ForgetRightRow() {
    if (g_w.button) WC::Unbind(g_w.button);
    g_w = Widgets{};
    g_heldVis = g_heldAnswer = -1;
    g_paintedRevision = 0;
}

}  // namespace ui::pause_players::detail
