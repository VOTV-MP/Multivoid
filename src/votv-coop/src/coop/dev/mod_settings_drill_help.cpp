// coop/dev/mod_settings_drill_help.cpp -- the headers arm's judges of the Help section: the fact row "Other mods" against the
// census of the other mods (the drill mods_drill plants folders of its own, so a run with it judges a list), and what the press
// of the act [Open folder] asked Windows for. The opener's stand-in records and opens nothing. The act [Write a report] must
// open the report window. See mod_settings_drill_detail.h.

#include "mod_settings_drill_detail.h"

#include "coop/config/config.h"
#include "coop/mod_environment/mod_environment.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/bug_report_window.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/open_in_windows.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <cstdint>
#include <optional>
#include <string>

namespace coop::dev::mod_settings_drill::detail::help_section {
namespace {

namespace MS = ui::mod_settings;
namespace OW = ui::open_in_windows;
namespace R  = ue_wrap::reflection;
namespace U  = ue_wrap::umg;

constexpr const char* kOtherMods = "help_other_mods";   // the fact's identifier in the table
constexpr const char* kWarningWords = "They are not tested in co-op.";   // the msgid the row's description ends with

// ESlateVisibility: neither Collapsed nor Hidden; nullopt when it cannot be read.
std::optional<bool> Shown(void* widget) {
    const std::optional<uint8_t> v = U::WidgetVisibility(widget);
    if (!v) return std::nullopt;
    return *v != 1 && *v != 2;
}

}  // namespace

bool JudgeOtherMods(size_t& mods, std::string& why) {
    const auto& others = coop::mod_environment::Others();
    mods = others.size();
    void* const row = MS::NamedRow(kOtherMods);
    const std::optional<bool> shown = Shown(row);
    if (!shown) {
        why = "the Other mods row is not there or its visibility cannot be read";
        return false;
    }
    if (*shown != !others.empty()) {
        why = "the Other mods row is " + std::string(*shown ? "shown" : "hidden") + " with " + std::to_string(mods) + " other mods";
        return false;
    }
    if (others.empty()) {
        UE_LOGI("%s: headers: help: no other mod, and the Other mods row is hidden", kTag);
        return true;
    }
    std::string list;
    for (const coop::mod_environment::OtherMod& m : others) {
        if (!list.empty()) list += ", ";
        list += coop::mod_environment::NameAndVersion(m);
    }
    // The value is the button's painted text; the description is the slot's own field, shown on hover.
    std::wstring value;
    void* const button = MS::NamedControl(kOtherMods);
    void* const text = button ? U::ChildAt(button, 0) : nullptr;
    if (!text || !MS::calls::GetText(text, L"TextBlock", L"GetText", value)) {
        why = "the Other mods row's value could not be read";
        return false;
    }
    if (value != std::to_wstring(mods)) {
        why = "the Other mods row reads '" + coop::text::ToUtf8(value) + "' with " + std::to_string(mods) + " other mods";
        return false;
    }
    const int32_t at = R::FindPropertyOffset(R::ClassOf(row), L"description");
    if (at < 0) {
        why = "the slot has no description field: the game's class changed";
        return false;
    }
    const std::wstring said = ue_wrap::ftext_utils::FTextToString(static_cast<const uint8_t*>(row) + at);
    const std::wstring want = coop::text::FromUtf8Lossy(list.c_str()) + L"\n" +
                              coop::text::FromUtf8Lossy(l10n::T(kWarningWords));
    if (said != want) {
        why = "the Other mods row's description is '" + coop::text::ToUtf8(said) + "', not the census's list and the warning";
        return false;
    }
    UE_LOGI("%s: headers: help: the Other mods row lists %zu mods: %s", kTag, mods, list.c_str());
    return true;
}

void ArmPress() {
    OW::DevRecordOnly(true);
    if (RedNow() == RedArm::ActStaged) MS::DevActsStage(true);
}

Act JudgePress(std::string& why) {
    const std::wstring& asked = OW::DevAskedFolder();
    if (asked.empty()) return Act::Wait;
    if (MS::NamedStaged(kOpenFolder)) {
        why = "the press of [Open folder] staged a value for the act: it stands in the stage as a row with a value does";
        return Act::Fails;
    }
    if (asked != coop::config::SettingsFilePath()) {
        why = "[Open folder] asked for a path that is not the settings file";
        return Act::Fails;
    }
    UE_LOGI("%s: headers: help: [Open folder] asked for the settings file and staged nothing", kTag);
    return Act::Holds;
}

Act JudgeReport() {
    if (!ui::bug_report_window::DevParts()) return Act::Wait;
    ui::bug_report_window::Close("drill");
    UE_LOGI("%s: headers: help: [Write a report] opened the report window", kTag);
    return Act::Holds;
}

void End() {
    OW::DevRecordOnly(false);
    MS::DevActsStage(false);
    ui::bug_report_window::Close("drill");
}

}  // namespace coop::dev::mod_settings_drill::detail::help_section
