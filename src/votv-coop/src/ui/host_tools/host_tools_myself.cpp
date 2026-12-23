// ui/host_tools/host_tools_myself.cpp -- see ui/host_tools/host_tools_myself.h.

#include "ui/host_tools/host_tools_myself.h"

#include "coop/cheats/self_teleport.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/freecam.h"
#include "coop/dev/pos_hud.h"
#include "coop/dev/restore_vitals.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "l10n/l10n.h"
#include "ui/host_tools/host_tools_rows.h"
#include "ui/host_tools/host_tools_tab.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <string>

namespace ui::host_tools {
namespace {

namespace G  = coop::permissions::grants;
namespace LG = coop::session::local_grants;
namespace R  = ui::host_tools::row_kit;
namespace U  = ue_wrap::umg;
namespace WC = ue_wrap::widget_click;

constexpr const char* kNotAllowed = L10N_MARK("the host has not allowed this");

// The guest's own conveniences are the host's to allow, and no host judges them: each click asks for the right again.
bool Cheats() { return LG::Has(G::Projected::Cheats); }

void OnUnstuck(void*, void*) { coop::cheats::self_teleport::Unstuck(); }

void OnRestore(void*, void*) {
    if (coop::dev_gate::Allowed()) coop::dev::restore_vitals::RestoreFor(0);   // it writes the save slot: a host tool
}

void OnTeleport(void*, void*) {
    if (Cheats()) coop::cheats::self_teleport::ToPlayer(0);
}

void OnFreecam(void*, void*) {
    if (LG::Has(G::Projected::Freecam)) coop::dev::freecam::SetActive(!coop::dev::freecam::IsActive());
}

void OnReadout(void*, void*) {
    if (LG::Has(G::Projected::Hud)) coop::dev::pos_hud::SetVisible(!coop::dev::pos_hud::IsVisible());
}

class Myself final : public Tab {
public:
    const char* Name() const override { return L10N_MARK("Myself"); }
    bool Offered() const override { return true; }
    bool TwoPane() const override { return false; }
    bool Build(const TabParts& parts) override;
    void Show() override;
    void Hide() override {}
    void Tick() override { ReadTools(); }
    void Forget() override;

    void* unstuckBtn_ = nullptr;
    void* restoreBtn_ = nullptr;
    void* teleportBtn_ = nullptr;
    void* freecamBtn_ = nullptr;
    R::Check readoutBox_;

private:
    void ReadTools();

    R::Row unstuck_, restore_, teleport_, freecam_, readout_;
    int camShown_ = -1;      // the camera's state the button says now, -1 never written
    int readoutShown_ = -1;  // the readout's state the square shows
};

bool Bind(void* button, WC::Handler handler) { return button && WC::BindClicked(button, handler); }

bool Myself::Build(const TabParts& parts) {
    void* const column = parts.detail;
    if (!R::Add(column, l10n::T("Unstuck"), std::string(), unstuck_) ||
        !R::Add(column, l10n::T("Restore my vitals"), std::string(), restore_) ||
        !R::Add(column, l10n::T("Teleport to the host"), std::string(), teleport_) ||
        !R::Add(column, l10n::T("Free camera"),
                l10n::T("HOME also toggles it. WASD move, Space and Ctrl up and down, Shift fast, wheel changes the speed."),
                freecam_) ||
        !R::Add(column, l10n::T("Position readout"), std::string(), readout_))
        return false;
    R::SetText(unstuck_.note, l10n::T("to the nearest safe floor"));
    R::SetText(restore_.note, l10n::T("food, sleep and health"));
    unstuckBtn_ = R::AddButton(unstuck_.controls, parts.buttonDonor, l10n::T("Move me"));
    restoreBtn_ = R::AddButton(restore_.controls, parts.buttonDonor, l10n::T("Restore"));
    teleportBtn_ = R::AddButton(teleport_.controls, parts.buttonDonor, l10n::T("Teleport"));
    freecamBtn_ = R::AddButton(freecam_.controls, parts.buttonDonor, l10n::Tc("setting_value", "Off"));
    if (!R::AddCheck(readout_.controls, readoutBox_)) return false;
    return Bind(unstuckBtn_, &OnUnstuck) && Bind(restoreBtn_, &OnRestore) && Bind(teleportBtn_, &OnTeleport) &&
           Bind(freecamBtn_, &OnFreecam) && Bind(readoutBox_.button, &OnReadout);
}

void Myself::Show() {
    const bool host = coop::dev_gate::Allowed();   // or a solo game
    R::SetShown(restore_.box, host);
    R::SetShown(teleport_.box, !host && Cheats());
    const bool camera = LG::Has(G::Projected::Freecam), readout = LG::Has(G::Projected::Hud);
    U::SetWidgetEnabled(freecamBtn_, camera);
    U::SetWidgetEnabled(readoutBox_.button, readout);
    R::SetText(freecam_.note, camera ? std::string() : std::string(l10n::T(kNotAllowed)));
    R::SetText(readout_.note, readout ? std::string() : std::string(l10n::T(kNotAllowed)));
    ReadTools();
}

// The camera and the readout are read, since nothing announces them: the game window's HOME key toggles the camera.
void Myself::ReadTools() {
    const int cam = coop::dev::freecam::IsActive() ? 1 : 0;
    if (cam != camShown_) {
        camShown_ = cam;
        R::SetButtonLabel(freecamBtn_, cam ? l10n::Tc("setting_value", "On") : l10n::Tc("setting_value", "Off"));
    }
    const int readout = coop::dev::pos_hud::IsVisible() ? 1 : 0;
    if (readout != readoutShown_) {
        readoutShown_ = readout;
        R::PaintCheck(readoutBox_, readout != 0);
    }
}

void Myself::Forget() {
    for (void* button : {unstuckBtn_, restoreBtn_, teleportBtn_, freecamBtn_, readoutBox_.button})
        if (button) WC::Unbind(button);
    unstuck_ = restore_ = teleport_ = freecam_ = readout_ = R::Row{};
    unstuckBtn_ = restoreBtn_ = teleportBtn_ = freecamBtn_ = nullptr;
    readoutBox_ = R::Check{};
    camShown_ = readoutShown_ = -1;
}

Myself g_myself;

}  // namespace

Tab& MyselfTab() { return g_myself; }

namespace myself {

void* DevUnstuckButton() { return g_myself.unstuckBtn_; }
void* DevRestoreButton() { return g_myself.restoreBtn_; }
void* DevTeleportButton() { return g_myself.teleportBtn_; }
void* DevFreecamButton() { return g_myself.freecamBtn_; }
void* DevReadoutButton() { return g_myself.readoutBox_.button; }

}  // namespace myself
}  // namespace ui::host_tools
