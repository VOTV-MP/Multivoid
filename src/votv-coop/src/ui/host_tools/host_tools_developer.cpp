// ui/host_tools/host_tools_developer.cpp -- see ui/host_tools/host_tools_developer.h.

#include "ui/host_tools/host_tools_developer.h"

#include "coop/cheats/world_cheats.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/pos_hud.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "ui/host_tools/host_tools_rows.h"
#include "ui/host_tools/host_tools_tab.h"
#include "ui/native_screen.h"
#include "ue_wrap/core/cached_obj_ref.h"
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

// The object labels' one row: the [dev] rows of their switches, the words they stand under and the radii the button steps
// through.
constexpr int kLabelChecks = 5;
const CR::FlagRow* const kLabelRows[kLabelChecks] = {&CR::rows::object_overlay, &CR::rows::object_overlay_names,
                                                     &CR::rows::object_overlay_net, &CR::rows::object_overlay_phys,
                                                     &CR::rows::object_overlay_health};
constexpr const char* kLabelWords[kLabelChecks] = {"On", "Names", "Net", "Physics", "Health"};
constexpr int kRadiiM[] = {10, 25, 50, 100};
constexpr float kPairGapPx = 14.f, kWordGapPx = 6.f;  // before a word and its square; between the two

std::string RadiusWord() { return std::to_string(CF::ResolveInt(CR::rows::object_overlay_radius)) + " m"; }

void OnReadout(void*, void*) {
    if (LG::Has(G::Projected::Hud)) coop::dev::pos_hud::SetVisible(!coop::dev::pos_hud::IsVisible());
}

void OnLabelCheck(void* button, void*);
void OnLabelRadius(void*, void*);
void OnLabelRows();
bool Bind(void* button, WC::Handler handler) { return button && WC::BindClicked(button, handler); }

class Developer final : public Tab {
public:
    const char* Name() const override { return "Developer"; }
    // Not to a guest whom the host has allowed neither of its two tools.
    bool Offered() const override {
        return coop::cheats::world_cheats::Developer() &&
               (LG::Has(G::Projected::Hud) || LG::Has(G::Projected::Overlay));
    }
    bool TwoPane() const override { return false; }
    bool Build(const TabParts& parts) override;
    void Show() override;
    void Hide() override {}
    void Tick() override { ReadReadout(); }
    void Forget() override;

    R::Check readoutBox_;

    int   LabelOf(void* button) const;  // which of the labels' switches the button is, -1 for none
    void* LabelButton(int i) const { return labelChecks_[i].button; }
    void  LabelRowsSet();               // a [dev] row of the labels was set

private:
    bool BuildLabels(void* column, void* buttonDonor);
    void PaintLabels();  // the labels row as the [dev] rows and the rights are now
    void ReadReadout();

    void*    radiusBtn_ = nullptr;
    R::Check labelChecks_[kLabelChecks];
    ue_wrap::CachedObjRef labelsBox_;  // the labels row; dead with the window, so a later row change paints nothing

    R::Row readout_, labels_;
    int readoutShown_ = -1;  // the readout's state the square shows
};

bool Developer::Build(const TabParts& parts) {
    void* const column = parts.detail;
    if (!R::Add(column, "Position readout", std::string(), readout_)) return false;
    if (!R::AddCheck(readout_.controls, readoutBox_) || !BuildLabels(column, parts.buttonDonor)) return false;
    return Bind(readoutBox_.button, &OnReadout);
}

bool Developer::BuildLabels(void* column, void* buttonDonor) {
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
void Developer::PaintLabels() {
    const bool granted = LG::Has(G::Projected::Overlay);
    for (int i = 0; i < kLabelChecks; ++i) {
        U::SetWidgetEnabled(labelChecks_[i].button, granted);
        R::PaintCheck(labelChecks_[i], CF::ResolveFlag(*kLabelRows[i]));
    }
    U::SetWidgetEnabled(radiusBtn_, granted);
    R::SetButtonLabel(radiusBtn_, RadiusWord());
    R::SetAllowed(labels_.note, granted);
}

void Developer::Show() {
    const bool readout = LG::Has(G::Projected::Hud);
    U::SetWidgetEnabled(readoutBox_.button, readout);
    R::SetAllowed(readout_.note, readout);
    PaintLabels();
    ReadReadout();
}

// The readout is read, since nothing announces it.
void Developer::ReadReadout() {
    const int readout = coop::dev::pos_hud::IsVisible() ? 1 : 0;
    if (readout != readoutShown_) {
        readoutShown_ = readout;
        R::PaintCheck(readoutBox_, readout != 0);
    }
}

void Developer::Forget() {
    if (readoutBox_.button) WC::Unbind(readoutBox_.button);
    for (const R::Check& box : labelChecks_)
        if (box.button) WC::Unbind(box.button);
    if (radiusBtn_) WC::Unbind(radiusBtn_);
    readout_ = labels_ = R::Row{};
    for (R::Check& box : labelChecks_) box = R::Check{};
    radiusBtn_ = nullptr;
    labelsBox_.Reset();
    readoutBox_ = R::Check{};
    readoutShown_ = -1;
}

int Developer::LabelOf(void* button) const {
    for (int i = 0; i < kLabelChecks; ++i)
        if (labelChecks_[i].button == button) return i;
    return -1;
}

void Developer::LabelRowsSet() {
    if (labelsBox_.Get()) PaintLabels();
}

Developer g_developer;

// A click asks for the right again, as the cheats' clicks do; the row's subscriber paints the answer.
void OnLabelCheck(void* button, void*) {
    if (!LG::Has(G::Projected::Overlay)) return;
    const int i = g_developer.LabelOf(button);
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

void OnLabelRows() { g_developer.LabelRowsSet(); }

}  // namespace

Tab& DeveloperTab() { return g_developer; }

namespace developer {

void* DevReadoutButton() { return g_developer.readoutBox_.button; }
void* DevLabelsButton() { return g_developer.LabelButton(0); }

}  // namespace developer
}  // namespace ui::host_tools
