// ui/player_tools_pane.cpp -- F1 > Player tools > Myself (and Host tools > Myself): a player's tools for its own body.
//
// A client's own conveniences: teleport to the host, unstuck, and the local tools the host has granted (the free
// camera, the position readout). None of it writes the shared world: a body is its own machine's to place
// (coop/cheats/self_teleport) and a granted tool is local to this machine (coop/session/local_grants). The pane also
// says whether the host lets players use the cheat tools, the Items, Economy and Events beside it.

#include "ui/cheat_panes.h"

#include "coop/cheats/cheat_request.h"
#include "coop/cheats/self_teleport.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/freecam.h"
#include "coop/dev/pos_hud.h"
#include "coop/dev/restore_vitals.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "l10n/l10n.h"
#include "ui/f1_search.h"

#include "imgui.h"

namespace ui::cheat_panes {
namespace {

// Unstuck and the host's two local tools are in both Myselfs; Restore my vitals is the host's, Teleport to the host the
// client's.
const ui::f1_search::Entry kSearch[] = {
    {"Host tools", "Myself", "unstuck", L10N_MARK("Unstuck"),
     L10N_MARK("(Unstuck puts you on the nearest safe floor)"),
     "stuck wedged fell through gap rock trapped escape out of map underground"},
    {"Host tools", "Myself", "freecam", L10N_MARK("Free camera"),
     L10N_MARK("HOME also toggles it. WASD move, Space and Ctrl up and down, Shift fast, wheel changes the speed."),
     "ghost camera fly roam free cam noclip spectate look outside base"},
    {"Host tools", "Myself", "pos_hud", L10N_MARK("Position and camera readout"), nullptr,
     "coordinates xyz position location where am i camera readout"},
};
const ui::f1_search::Entry kSearchHost[] = {
    {"Host tools", "Myself", "restore_mine", L10N_MARK("Restore my vitals"), L10N_MARK("(food, sleep and health)"),
     "heal needs hunger food sleep tired health refill starving exhausted top up"},
};
const ui::f1_search::Entry kSearchClient[] = {
    {"Player tools", "Myself", "tp_to_host", L10N_MARK("Teleport to the host"), nullptr,
     "go to host warp travel bring me join friend far away"},
};
const ui::f1_search::Registrar kSearchReg(kSearch);
const ui::f1_search::Registrar kSearchRegPlayers(kSearch, "Player tools");
const ui::f1_search::Registrar kSearchRegHost(kSearchHost);
const ui::f1_search::Registrar kSearchRegClient(kSearchClient);

}  // namespace

void RenderMyself() {
    namespace G = coop::permissions::grants;
    namespace LG = coop::session::local_grants;
    const bool client = !coop::dev_gate::Allowed();

    ImGui::SeparatorText(l10n::Label(l10n::T("Move"), "myself_move"));
    // Teleport to the host is a cheat: offered while the host allows players cheats and has not withheld this player's
    // right. The gate is this menu's: the move is this machine's own (a modified client could make it anyway), and the
    // host's body is not moved by it.
    const bool mayCheat = client && CheatFrameNow().mayCheat;
    if (mayCheat) {
        if (ImGui::Button(l10n::Label(l10n::T("Teleport to the host"), "tp_to_host"))) coop::cheats::self_teleport::ToPlayer(0);
        ui::f1_search::Anchor("tp_to_host");
        ImGui::SameLine();
    }
    if (ImGui::Button(l10n::Label(l10n::T("Unstuck"), "unstuck"))) coop::cheats::self_teleport::Unstuck();
    ui::f1_search::Anchor("unstuck");
    ImGui::SameLine();
    ImGui::TextDisabled("%s", l10n::T("(Unstuck puts you on the nearest safe floor)"));
    // Refilling one's own vitals is a host tool (it writes the save slot): the host's Myself offers it, a client's does not.
    if (!client) {
        if (ImGui::Button(l10n::Label(l10n::T("Restore my vitals"), "restore_mine"))) coop::dev::restore_vitals::RestoreFor(0);
        ui::f1_search::Anchor("restore_mine");
        ImGui::SameLine();
        ImGui::TextDisabled("%s", l10n::T("(food, sleep and health)"));
    }

    ImGui::SeparatorText(l10n::Label(l10n::T("Tools the host grants"), "myself_grants"));
    if (LG::Has(G::Projected::Freecam)) {
        bool on = coop::dev::freecam::IsActive();
        if (ImGui::Checkbox(l10n::Label(l10n::T("Free camera"), "freecam"), &on)) coop::dev::freecam::SetActive(on);
        ImGui::TextDisabled("%s", l10n::T("HOME also toggles it. WASD move, Space and Ctrl up and down, Shift fast, wheel "
                                          "changes the speed."));
    } else {
        ImGui::TextDisabled("%s", l10n::T("Free camera: the host has not allowed this."));
    }
    ui::f1_search::Anchor("freecam");
    if (LG::Has(G::Projected::Hud)) {
        bool on = coop::dev::pos_hud::IsVisible();
        if (ImGui::Checkbox(l10n::Label(l10n::T("Position and camera readout"), "pos_hud"), &on))
            coop::dev::pos_hud::SetVisible(on);
    } else {
        ImGui::TextDisabled("%s", l10n::T("Position readout: the host has not allowed this."));
    }
    ui::f1_search::Anchor("pos_hud");

    if (client) {
        ImGui::Spacing();
        ImGui::SeparatorText(l10n::Label(l10n::T("Cheats"), "myself_cheats"));
        if (mayCheat)
            ImGui::TextUnformatted(l10n::T("The host lets players use cheats: Items, Economy and Events are on the left. "
                                           "Each use is a request the host checks and runs."));
        else if (CheatFrameNow().hostAllows)
            ImGui::TextDisabled("%s", l10n::T("The host has not given you the cheat tools."));
        else
            ImGui::TextDisabled("%s", l10n::T("The host has not allowed cheats."));
    }
}

}  // namespace ui::cheat_panes
