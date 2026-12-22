// coop/dev/mod_settings_drill_preview.cpp -- the nameplates arm's judges of the preview plate. With the style Off there is no
// plate, the caption says so, and nothing is offered to copy or to size. With a style that draws, a picked size builds the plate
// again at that size (at size 1 the preview's own scale is 2). See mod_settings_drill_detail.h.

#include "mod_settings_drill_detail.h"

#include "coop/config/config_registry.h"
#include "coop/player/plate_style.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>

namespace coop::dev::mod_settings_drill::detail::preview {
namespace {

namespace MS = ui::mod_settings;
namespace CR = coop::config_registry;
namespace PS = coop::plate_style;
namespace U  = ue_wrap::umg;

constexpr const char* kNoPlatesWords = "No nameplates are shown.";   // the msgid the preview's caption is given
constexpr const char* kSizePicked = "1.50";   // inside the row's range and no default
constexpr float kScaleAtOne = 2.f;            // the preview plate's scale at size 1
constexpr float kScaleSlack = 0.01f;

bool Near(float a, float b) { return std::fabs(a - b) < kScaleSlack; }

bool Enabled(void* control) {
    const std::optional<bool> e = U::WidgetIsEnabled(control);
    return e.has_value() && *e;
}

std::string Fixed(float v) { return std::to_string(v).substr(0, 4); }

}  // namespace

bool JudgeOff(std::string& why) {
    if (MS::NameplatePreviewHealth() != -1) {
        why = "off: the preview still draws a plate";
        return false;
    }
    std::wstring words;
    if (!MS::calls::GetText(MS::NameplatePreviewCaption(), L"TextBlock", L"GetText", words)) {
        why = "off: the preview's caption could not be read";
        return false;
    }
    if (words != coop::text::FromUtf8Lossy(l10n::T(kNoPlatesWords))) {
        why = "off: the preview's caption reads '" + coop::text::ToUtf8(words) + "'";
        return false;
    }
    if (Enabled(MS::NameplateCopyButton())) {
        why = "off: the Copy to Custom button answers, and there is no style to copy";
        return false;
    }
    if (Enabled(MS::Control(CR::rows::ui_plate_size.row))) {
        why = "off: the Size row answers, and there is no plate to size";
        return false;
    }
    return true;
}

bool PickSize(std::string& why) {
    MS::DevNameplatePick(CR::rows::ui_plate_preset.row, PS::PresetToken(PS::PresetId::Classic));
    const float before = MS::NameplatePreviewScale();
    if (!Near(before, kScaleAtOne)) {
        why = "size: with the size row at 1 the preview is built at scale " + Fixed(before) + ", not " + Fixed(kScaleAtOne);
        return false;
    }
    if (!MS::DevNameplatePick(CR::rows::ui_plate_size.row, kSizePicked)) {
        why = "size: the size row is not in the table";
        return false;
    }
    return true;
}

bool JudgeSize(std::string& why) {
    const float picked = std::strtof(kSizePicked, nullptr);
    std::string staged;
    if (!MS::Staged(CR::rows::ui_plate_size.row, staged) || !Near(std::strtof(staged.c_str(), nullptr), picked)) {
        why = "size: the picked size is not staged ('" + staged + "')";
        return false;
    }
    const float scale = MS::NameplatePreviewScale();
    if (!Near(scale, kScaleAtOne * picked)) {
        why = "size: after the size was picked the preview is built at scale " + Fixed(scale) + ", not " + Fixed(kScaleAtOne * picked);
        return false;
    }
    UE_LOGI("%s: nameplates: size %s: the preview was built again at scale %s", kTag, kSizePicked, Fixed(scale).c_str());
    return true;
}

}  // namespace coop::dev::mod_settings_drill::detail::preview
