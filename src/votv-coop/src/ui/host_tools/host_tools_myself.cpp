// ui/host_tools/host_tools_myself.cpp -- see ui/host_tools/host_tools_myself.h.

#include "ui/host_tools/host_tools_myself.h"

#include "coop/cheats/self_teleport.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/freecam.h"
#include "coop/dev/restore_vitals.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "l10n/l10n.h"
#include "ui/host_tools/host_tools_rows.h"
#include "ui/host_tools/host_tools_tab.h"
#include "ui/mod_keys.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/widget_click.h"

#include <string>

namespace ui::host_tools {
namespace {

namespace G  = coop::permissions::grants;
namespace LG = coop::session::local_grants;
namespace R  = ui::host_tools::row_kit;
namespace WC = ue_wrap::widget_click;

// The guest's own conveniences are the host's to allow, and no host judges them: each click asks for the right again.
bool Cheats() { return LG::Has(G::Projected::Cheats); }

void OnRestore(void*, void*) {
    if (coop::dev_gate::Allowed()) coop::dev::restore_vitals::RestoreFor(0);   // it writes the save slot: a host tool
}

void OnTeleport(void*, void*) {
    if (Cheats()) coop::cheats::self_teleport::ToPlayer(0);
}

void OnFreecam(void*, void*) {
    if (LG::Has(G::Projected::Freecam)) coop::dev::freecam::SetActive(!coop::dev::freecam::IsActive());
}

class Myself final : public Tab {
public:
    const char* Name() const override { return L10N_MARK("Myself"); }
    bool Offered() const override { return true; }
    bool TwoPane() const override { return false; }
    bool Build(const TabParts& parts) override;
    void Show() override;
    void Hide() override {}
    void Tick() override { ReadCamera(); }
    void Forget() override;

    void* restoreBtn_ = nullptr;
    void* teleportBtn_ = nullptr;
    void* freecamBtn_ = nullptr;

private:
    void ReadCamera();

    R::Row restore_, teleport_, freecam_;
    int camShown_ = -1;  // the camera's state the button says now, -1 never written
};

bool Bind(void* button, WC::Handler handler) { return button && WC::BindClicked(button, handler); }

// What the camera's row says under its name: the flight's keys, and first the camera's own key, named from its row, when
// a press of it turns the camera.
std::string CameraHelp() {
    const std::string key = ui::mod_keys::CameraKeyName();
    char line[256];
    if (!key.empty() &&
        l10n::Fmt(line, sizeof(line),
                  l10n::T("%s also toggles it. WASD move, Space and Ctrl up and down, Shift fast, wheel changes the speed."),
                  key.c_str()) >= 0)
        return line;
    return l10n::T("WASD move, Space and Ctrl up and down, Shift fast, wheel changes the speed.");
}

bool Myself::Build(const TabParts& parts) {
    void* const column = parts.detail;
    if (!R::Add(column, l10n::T("Restore my vitals"), std::string(), restore_) ||
        !R::Add(column, l10n::T("Teleport to the host"), std::string(), teleport_) ||
        !R::Add(column, l10n::T("Free camera"), CameraHelp(), freecam_))
        return false;
    R::SetText(restore_.note, l10n::T("food, sleep and health"));
    restoreBtn_ = R::AddButton(restore_.controls, parts.buttonDonor, l10n::T("Restore"));
    teleportBtn_ = R::AddButton(teleport_.controls, parts.buttonDonor, l10n::T("Teleport"));
    freecamBtn_ = R::AddButton(freecam_.controls, parts.buttonDonor, l10n::Tc("setting_value", "Off"));
    return Bind(restoreBtn_, &OnRestore) && Bind(teleportBtn_, &OnTeleport) && Bind(freecamBtn_, &OnFreecam);
}

void Myself::Show() {
    const bool host = coop::dev_gate::Allowed();   // or a solo game
    R::SetShown(restore_.box, host);
    R::SetShown(teleport_.box, !host && Cheats());
    R::SetShown(freecam_.box, LG::Has(G::Projected::Freecam));
    ReadCamera();
}

// The camera is read, since nothing announces it: its own key (ui/camera_key) toggles it too.
void Myself::ReadCamera() {
    const int cam = coop::dev::freecam::IsActive() ? 1 : 0;
    if (cam != camShown_) {
        camShown_ = cam;
        R::SetButtonLabel(freecamBtn_, cam ? l10n::Tc("setting_value", "On") : l10n::Tc("setting_value", "Off"));
    }
}

void Myself::Forget() {
    for (void* button : {restoreBtn_, teleportBtn_, freecamBtn_})
        if (button) WC::Unbind(button);
    restore_ = teleport_ = freecam_ = R::Row{};
    restoreBtn_ = teleportBtn_ = freecamBtn_ = nullptr;
    camShown_ = -1;
}

Myself g_myself;

}  // namespace

Tab& MyselfTab() { return g_myself; }

namespace myself {

void* DevRestoreButton() { return g_myself.restoreBtn_; }
void* DevTeleportButton() { return g_myself.teleportBtn_; }
void* DevFreecamButton() { return g_myself.freecamBtn_; }

}  // namespace myself
}  // namespace ui::host_tools
