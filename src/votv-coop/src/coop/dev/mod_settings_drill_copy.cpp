// coop/dev/mod_settings_drill_copy.cpp -- the nameplates arm's judges of the legs from Copy to Custom on: the button's words, the
// values the copy stages, what Back leaves, the screen opened again, and what Apply and the game's Reset store. The presses and the
// steps between them are in mod_settings_drill_nameplates.cpp. See mod_settings_drill_detail.h.

#include "mod_settings_drill_detail.h"

#include "coop/config/config_registry.h"
#include "coop/player/plate_style.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"

#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::copy {
namespace {

namespace RV = coop::rig_verdict;
namespace MS = ui::mod_settings;
namespace CR = coop::config_registry;
namespace PS = coop::plate_style;
namespace U  = ue_wrap::umg;
namespace NP = coop::dev::mod_settings_drill::detail::nameplates;

constexpr const char* kCopyWords = "Copy";   // the msgid the section gives its button

// What the config holds of `row` in a snapshot, or "<none>".
std::string StoredOf(const std::vector<MS::SavedValue>& now, const CR::Row* row) {
    for (const MS::SavedValue& s : now)
        if (s.row == row) return s.token;
    return "<none>";
}

// The config holds the style `preset` and the twelve rows of `spec`, and nothing is staged: the first that does not is said in `why`.
bool StoredIs(const char* preset, const PS::PlateSpec& spec, const char* what, char* why, size_t len) {
    const std::vector<MS::SavedValue> now = MS::Snapshot();
    const std::string style = StoredOf(now, CR::rows::ui_plate_preset.row);
    if (style != preset) {
        std::snprintf(why, len, "%s: the stored style is '%s', not '%s'", what, style.c_str(), preset);
        return false;
    }
    for (int k = 0; k < PS::kElementCount; ++k) {
        const std::string got = StoredOf(now, NP::ElementRow(k));
        const char* want = PS::ElementToken(spec, static_cast<PS::Element>(k));
        if (got != want) {
            std::snprintf(why, len, "%s: the stored row %s holds '%s', not '%s'", what, NP::ElementRow(k)->key, got.c_str(), want);
            return false;
        }
    }
    std::string staged;
    for (const MS::SavedValue& s : now)
        if (MS::Staged(s.row, staged)) {
            std::snprintf(why, len, "%s: %s is still staged as '%s'", what, s.row->key, staged.c_str());
            return false;
        }
    return true;
}

}  // namespace

RV::Outcome JudgeButton(std::string& why) {
    std::wstring words;
    void* const button = MS::NameplateCopyButton();
    void* const text = button ? U::ChildAt(button, 0) : nullptr;
    if (!text || !MS::calls::GetText(text, L"TextBlock", L"GetText", words)) {
        why = "the Copy to Custom button's words could not be read";
        return RV::Outcome::Invalid;
    }
    if (words != coop::text::FromUtf8Lossy(l10n::T(kCopyWords))) {
        why = "the Copy to Custom button reads '" + coop::text::ToUtf8(words) + "'";
        return RV::Outcome::Fail;
    }
    return RV::Outcome::Pass;
}

bool JudgeCopy(std::string& why) {
    char buf[320] = {};
    const PS::PlateSpec& terminal = PS::Preset(PS::PresetId::Terminal);
    if (!NP::JudgeRows(terminal, true, "copy", buf, sizeof(buf), true) ||
        !NP::PreviewIs(NP::HealthKind(terminal), "copy", buf, sizeof(buf))) {
        why = buf;
        return false;
    }
    std::string staged;
    // Every row Terminal's value differs from the seed in is staged with that value; a row it equals has nothing to stage.
    for (int k = 0; k < PS::kElementCount; ++k) {
        const char* want = PS::ElementToken(terminal, static_cast<PS::Element>(k));
        const bool differs = std::string(want) != NP::SeedToken(k);
        const bool has = MS::Staged(NP::ElementRow(k), staged);
        if (differs != has || (has && staged != want)) {
            std::snprintf(buf, sizeof(buf), "copy: the row %s should %s staged as '%s' and %s", NP::ElementRow(k)->key,
                          differs ? "be" : "not be", want, has ? staged.c_str() : "holds nothing staged");
            why = buf;
            return false;
        }
    }
    UE_LOGI("%s: nameplates: copy from terminal staged its values and custom, rows open", kTag);
    return true;
}

bool JudgeBack(const std::vector<MS::SavedValue>& seeded, std::string& why) {
    char buf[320] = {};
    const std::vector<MS::SavedValue> now = MS::Snapshot();
    std::string staged;
    for (const MS::SavedValue& s : now) {
        if (MS::Staged(s.row, staged)) {
            std::snprintf(buf, sizeof(buf), "back: %s is still staged as '%s'", s.row->key, staged.c_str());
            why = buf;
            return false;
        }
    }
    for (size_t i = 0; i < now.size() && i < seeded.size(); ++i)
        if (now[i].token != seeded[i].token) {
            std::snprintf(buf, sizeof(buf), "back: %s holds '%s' after Back, the drill left '%s'", now[i].row->key, now[i].token.c_str(),
                          seeded[i].token.c_str());
            why = buf;
            return false;
        }
    return true;
}

bool JudgeReopened(std::string& why) {
    char buf[320] = {};
    const PS::PlateSpec& stored = PS::Preset(PS::PresetId::Terminal);
    if (!NP::JudgeRows(stored, false, "reopened", buf, sizeof(buf)) ||
        !NP::PreviewIs(NP::HealthKind(stored), "reopened", buf, sizeof(buf))) {
        why = buf;
        return false;
    }
    return true;
}

bool JudgeFollow(std::string& why) {
    char buf[320] = {};
    if (!NP::PreviewIs(NP::HealthKind(PS::Preset(PS::PresetId::Hud)), "reopened, then Hud picked", buf, sizeof(buf))) {
        why = buf;
        return false;
    }
    UE_LOGI("%s: nameplates: reopened: the preview stands on the stored style and follows a pick", kTag);
    return true;
}

bool JudgeApply(std::string& why) {
    char buf[320] = {};
    if (!StoredIs("custom", PS::Preset(PS::PresetId::Terminal), "apply", buf, sizeof(buf))) {
        why = buf;
        return false;
    }
    UE_LOGI("%s: nameplates: Apply stored Terminal's rows and the style custom", kTag);
    return true;
}

bool JudgeReset(std::string& why) {
    char buf[320] = {};
    if (!StoredIs(CR::rows::ui_plate_preset.row->defS, PS::Preset(PS::PresetId::Terminal), "reset", buf, sizeof(buf))) {
        why = buf;
        return false;
    }
    return true;
}

}  // namespace coop::dev::mod_settings_drill::detail::copy
