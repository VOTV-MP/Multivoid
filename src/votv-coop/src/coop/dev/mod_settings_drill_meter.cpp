// coop/dev/mod_settings_drill_meter.cpp -- the headers arm's judge of the Voice chat section's microphone row, at the main menu:
// hidden in Push to talk, standing in Open mic unless voice chat is off, nothing staged for it and its slider closed to the
// pointer. It picks the Talk mode and Voice chat rows as a player does and puts their choices back; nothing is applied. The
// level itself needs a session and is not judged. See mod_settings_drill_detail.h.

#include "mod_settings_drill_detail.h"

#include "coop/config/config_registry.h"
#include "ui/mod_settings/mod_settings.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <cstdint>
#include <optional>
#include <string>

namespace coop::dev::mod_settings_drill::detail::meter_row {
namespace {

namespace CR = coop::config_registry;
namespace MS = ui::mod_settings;
namespace U  = ue_wrap::umg;

constexpr const char* kMicLevel = "voice_mic_level";   // the meter's identifier in the table
constexpr uint8_t kHitTestInvisible = 3;               // ESlateVisibility

// The meter's row read after `row` is picked as `value`: false with `why` when it does not stand as `want` says.
bool StandsAfter(const coop::config_registry::Row* row, const char* value, bool want, const char* name, std::string& why) {
    if (!MS::DevNameplatePick(row, value)) {
        why = "the Talk mode or the Voice chat row could not be picked";
        return false;
    }
    const std::optional<uint8_t> v = U::WidgetVisibility(MS::NamedRow(kMicLevel));
    if (!v) {
        why = "the microphone row is not there or its visibility cannot be read";
        return false;
    }
    const bool stands = *v != 1 && *v != 2;   // neither Collapsed nor Hidden
    if (stands != want) {
        why = std::string("the microphone row ") + (stands ? "stands" : "is hidden") + " in " + name;
        return false;
    }
    return true;
}

bool JudgePicked(std::string& why) {
    const auto* const mode = CR::rows::voice_mode.row;
    const auto* const chat = CR::rows::voice_enabled.row;
    if (!StandsAfter(mode, "ptt", false, "Push to talk", why) || !StandsAfter(mode, "activation", true, "Open mic", why) ||
        !StandsAfter(chat, "0", false, "Open mic with voice chat off", why) || !StandsAfter(chat, "1", true, "Open mic", why) ||
        !StandsAfter(mode, "ptt", false, "Push to talk", why))
        return false;
    if (MS::NamedStaged(kMicLevel)) {
        why = "something is staged for the microphone row, which has no value";
        return false;
    }
    const std::optional<uint8_t> slider = U::WidgetVisibility(MS::NamedControl(kMicLevel));
    if (!slider || *slider != kHitTestInvisible) {
        why = "the microphone row's slider takes the pointer";
        return false;
    }
    return true;
}

}  // namespace

bool Judge(std::string& why) {
    std::string mode, on;
    if (!MS::WidgetValue(CR::rows::voice_mode.row, mode) || !MS::WidgetValue(CR::rows::voice_enabled.row, on)) {
        why = "the Talk mode or the Voice chat row could not be read";
        return false;
    }
    if (RedNow() == RedArm::MeterAlways) MS::DevMeterAlways(true);
    bool ok = MS::DevNameplatePick(CR::rows::voice_enabled.row, "1");
    if (!ok) why = "the Voice chat row could not be picked";
    ok = ok && JudgePicked(why);
    MS::DevNameplatePick(CR::rows::voice_enabled.row, on);
    MS::DevNameplatePick(CR::rows::voice_mode.row, mode);
    if (ok)
        UE_LOGI("%s: headers: voice: the microphone row is hidden in Push to talk and in Open mic with voice chat off, stands in "
                "Open mic, nothing is staged for it and its slider takes no pointer",
                kTag);
    return ok;
}

void End() { MS::DevMeterAlways(false); }

}  // namespace coop::dev::mod_settings_drill::detail::meter_row
