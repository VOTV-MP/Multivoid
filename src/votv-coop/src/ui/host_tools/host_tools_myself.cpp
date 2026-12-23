// ui/host_tools/host_tools_myself.cpp -- see ui/host_tools/host_tools_myself.h.

#include "ui/host_tools/host_tools_myself.h"

#include "coop/cheats/self_teleport.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/dev_gate.h"
#include "coop/dev/freecam.h"
#include "coop/dev/pos_hud.h"
#include "coop/dev/restore_vitals.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "l10n/l10n.h"
#include "ui/host_tools/host_tools_rows.h"
#include "ui/host_tools/host_tools_tab.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"

#include <string>

namespace ui::host_tools {
namespace {

namespace CF = coop::config;
namespace CR = ::coop::config_registry;
namespace G  = coop::permissions::grants;
namespace LG = coop::session::local_grants;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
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

// The developer's object labels, one row: the [dev] rows of their switches, the words they stand under and the radii the
// button steps through. English, as the developer's controls are.
constexpr int kLabelChecks = 5;
const CR::FlagRow* const kLabelRows[kLabelChecks] = {&CR::rows::object_overlay, &CR::rows::object_overlay_names,
                                                     &CR::rows::object_overlay_net, &CR::rows::object_overlay_phys,
                                                     &CR::rows::object_overlay_health};
constexpr const char* kLabelWords[kLabelChecks] = {"On", "Names", "Net", "Physics", "Health"};
constexpr int kRadiiM[] = {10, 25, 50, 100};
constexpr float kPairGapPx = 14.f, kWordGapPx = 6.f;  // before a word and its square; between the two

std::string RadiusWord() { return std::to_string(CF::ResolveInt(CR::rows::object_overlay_radius)) + " m"; }

void OnLabelCheck(void* button, void*);
void OnLabelRadius(void*, void*);
void OnLabelRows();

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

    int   LabelOf(void* button) const;  // which of the labels' switches the button is, -1 for none
    void* LabelButton(int i) const { return labelChecks_[i].button; }
    void  LabelRowsSet();               // a [dev] row of the labels was set

private:
    bool BuildLabels(void* column, void* buttonDonor);
    void PaintLabels();  // the labels row as the [dev] rows and the rights are now
    void ReadTools();

    void*    radiusBtn_ = nullptr;
    R::Check labelChecks_[kLabelChecks];
    ue_wrap::CachedObjRef labelsBox_;  // the labels row; dead with the window, so a later row change paints nothing

    R::Row unstuck_, restore_, teleport_, freecam_, readout_, labels_;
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
    if (!R::AddCheck(readout_.controls, readoutBox_) || !BuildLabels(column, parts.buttonDonor)) return false;
    return Bind(unstuckBtn_, &OnUnstuck) && Bind(restoreBtn_, &OnRestore) && Bind(teleportBtn_, &OnTeleport) &&
           Bind(freecamBtn_, &OnFreecam) && Bind(readoutBox_.button, &OnReadout);
}

bool Myself::BuildLabels(void* column, void* buttonDonor) {
    if (!R::Add(column, "Object labels", std::string(), labels_)) return false;
    // Followed before the first read; a second build subscribes the same pairs again, which is a no-op.
    for (const CR::FlagRow* row : kLabelRows) CF::Subscribe(*row, &OnLabelRows);
    CF::Subscribe(CR::rows::object_overlay_radius, &OnLabelRows);
    for (int i = 0; i < kLabelChecks; ++i) {
        void* const word = R::Text(labels_.controls, kLabelWords[i], false);
        if (!word || !R::AddCheck(labels_.controls, labelChecks_[i])) return false;
        NS::SetSlotPadding(NS::SlotOf(word), P::off::UHorizontalBoxSlot_Padding, i ? kPairGapPx : 0.f, 0.f, kWordGapPx,
                           0.f);
        if (!Bind(labelChecks_[i].button, &OnLabelCheck)) return false;
    }
    radiusBtn_ = R::AddButton(labels_.controls, buttonDonor, RadiusWord(), kPairGapPx);
    labelsBox_.Set(labels_.box);
    return Bind(radiusBtn_, &OnLabelRadius);
}

// Read when the tab shows, when a right changes and when one of the rows is set.
void Myself::PaintLabels() {
    R::SetShown(labels_.box, coop::dev_gate::DevKeysOn());
    const bool granted = LG::Has(G::Projected::Overlay);
    for (int i = 0; i < kLabelChecks; ++i) {
        U::SetWidgetEnabled(labelChecks_[i].button, granted);
        R::PaintCheck(labelChecks_[i], CF::ResolveFlag(*kLabelRows[i]));
    }
    U::SetWidgetEnabled(radiusBtn_, granted);
    R::SetButtonLabel(radiusBtn_, RadiusWord());
    R::SetText(labels_.note, granted ? std::string() : std::string(l10n::T(kNotAllowed)));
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
    PaintLabels();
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
    for (const R::Check& box : labelChecks_)
        if (box.button) WC::Unbind(box.button);
    if (radiusBtn_) WC::Unbind(radiusBtn_);
    unstuck_ = restore_ = teleport_ = freecam_ = readout_ = labels_ = R::Row{};
    for (R::Check& box : labelChecks_) box = R::Check{};
    radiusBtn_ = nullptr;
    labelsBox_.Reset();
    unstuckBtn_ = restoreBtn_ = teleportBtn_ = freecamBtn_ = nullptr;
    readoutBox_ = R::Check{};
    camShown_ = readoutShown_ = -1;
}

int Myself::LabelOf(void* button) const {
    for (int i = 0; i < kLabelChecks; ++i)
        if (labelChecks_[i].button == button) return i;
    return -1;
}

void Myself::LabelRowsSet() {
    if (labelsBox_.Get()) PaintLabels();
}

Myself g_myself;

// A click asks for the right again, as the cheats' clicks do; the row's subscriber paints the answer.
void OnLabelCheck(void* button, void*) {
    if (!LG::Has(G::Projected::Overlay)) return;
    const int i = g_myself.LabelOf(button);
    if (i >= 0) CF::SetValue(*kLabelRows[i], CF::ResolveFlag(*kLabelRows[i]) ? "0" : "1");
}

void OnLabelRadius(void*, void*) {
    if (!LG::Has(G::Projected::Overlay)) return;
    const auto now = CF::ResolveInt(CR::rows::object_overlay_radius);
    int next = kRadiiM[0];
    for (const int radius : kRadiiM)
        if (radius > now) {
            next = radius;
            break;
        }
    CF::SetValue(CR::rows::object_overlay_radius, std::to_string(next).c_str());
}

void OnLabelRows() { g_myself.LabelRowsSet(); }

}  // namespace

Tab& MyselfTab() { return g_myself; }

namespace myself {

void* DevUnstuckButton() { return g_myself.unstuckBtn_; }
void* DevRestoreButton() { return g_myself.restoreBtn_; }
void* DevTeleportButton() { return g_myself.teleportBtn_; }
void* DevFreecamButton() { return g_myself.freecamBtn_; }
void* DevReadoutButton() { return g_myself.readoutBox_.button; }
void* DevLabelsButton() { return g_myself.LabelButton(0); }

}  // namespace myself
}  // namespace ui::host_tools
