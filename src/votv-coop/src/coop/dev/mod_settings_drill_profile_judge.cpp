// coop/dev/mod_settings_drill_profile_judge.cpp -- what each leg of the mod-settings drill's profile arm must have left, judged: the
// bake's picture files, a skin pick, a name colour pick, Apply, a typed colour, Reset and Back. See mod_settings_drill_profile.cpp
// for the arm and mod_settings_drill_profile.h for what the two files share.

#include "mod_settings_drill_detail.h"
#include "mod_settings_drill_profile.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/local_body.h"
#include "coop/player/skin_registry.h"
#include "coop/session/rig_verdict.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/skin_thumbs.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace coop::dev::mod_settings_drill::detail::profile {
namespace {

namespace ST = ui::skin_thumbs;
namespace RV = coop::rig_verdict;
namespace MS = ui::mod_settings;
namespace CR = coop::config_registry;
namespace CF = coop::config;
namespace LB = coop::local_body;
namespace calls = ui::mod_settings::calls;

}  // namespace

// The bake's end, judged: each usable skin's picture file exists.
void JudgeBake() {
    g_usable = UsableSkins();
    for (const std::string& n : g_usable) {
        std::error_code ec;
        if (ST::StateOf(n) != ST::State::Ready || !std::filesystem::exists(ST::PathOf(n), ec)) {
            FinishF(RV::Outcome::Fail, "the picture of the usable skin %s was not baked: its file is missing", n.c_str());
            return;
        }
    }
    if (g_usable.size() < 2) {
        FinishF(RV::Outcome::Invalid, "the catalog offers %zu usable skin: a pick needs two", g_usable.size());
        return;
    }
    UE_LOGI("%s: profile: the %zu usable skins each have their picture file", kTag, g_usable.size());
    g_shotScrolled = false;
    Go(Step::Shot);
}

// What a pick of the skin list must have left: the skin row's handler fired, its widget holds the pick and so does the stage.
void JudgeSkinPick() {
    const MS::Counts seen = MS::Seen();
    if (seen.lastChanged != CR::rows::player_skin.row) {
        FinishF(RV::Outcome::Invalid, "the %s row's handler fired after the skin list's row was pressed, not the skin row's",
                seen.lastChanged ? seen.lastChanged->key : "?");
        return;
    }
    std::string widget, staged;
    if (!MS::WidgetValue(CR::rows::player_skin.row, widget)) {
        Finish(RV::Outcome::Invalid, "the skin row's widget could not be read after the pick");
        return;
    }
    if (widget != g_pick || !MS::Staged(CR::rows::player_skin.row, staged) || staged != g_pick) {
        FinishF(RV::Outcome::Fail, "after the pick of %s the skin row's widget holds '%s' and the stage holds '%s'", g_pick.c_str(),
                widget.c_str(), MS::Staged(CR::rows::player_skin.row, staged) ? staged.c_str() : "nothing");
        return;
    }
    UE_LOGI("%s: profile: the skin row changed to '%s' and staged it", kTag, g_pick.c_str());
}

// What the pick of a name colour preset must have left: the combo shows Default and its pair, the exact text row, holds "" both
// on the widget and in the stage.
void JudgeColourPick() {
    const MS::Counts seen = MS::Seen();
    if (seen.lastChanged != CR::rows::nick_color.row) {
        FinishF(RV::Outcome::Invalid, "the %s row's handler fired after the combo's row was pressed, not the name colour's",
                seen.lastChanged ? seen.lastChanged->key : "?");
        return;
    }
    std::string combo, text, staged;
    if (!MS::WidgetValue(CR::rows::nick_color.row, combo) || !MS::WidgetValue(CR::rows::nick_color.row, text, 1)) {
        Finish(RV::Outcome::Invalid, "the name colour widgets could not be read after the pick");
        return;
    }
    if (combo != "default" || !text.empty() || !MS::Staged(CR::rows::nick_color.row, staged, 1) || !staged.empty()) {
        FinishF(RV::Outcome::Fail, "after the pick of Default the combo shows '%s', the exact row shows '%s' and stages '%s'",
                combo.c_str(), text.c_str(), MS::Staged(CR::rows::nick_color.row, staged, 1) ? staged.c_str() : "nothing");
        return;
    }
    UE_LOGI("%s: profile: the name colour combo changed to Default; the exact row followed", kTag);
}

// Apply's end: the skin row asked the local body, the name colour row holds the colour, the game's own settings stayed as they were.
// False while the verdict is decided.
bool JudgeApply() {
    if (MS::Seen().skinWrites == g_before.skinWrites) {
        FinishF(RV::Outcome::Fail, "Apply asked the local body for no skin: the skin row showed %s", g_pick.c_str());
        return false;
    }
    const std::string colour = CF::ResolveString(CR::rows::nick_color);
    if (!colour.empty()) {
        FinishF(RV::Outcome::Fail, "after Apply the name colour row holds '%s', wanted the surfaces' own colours ('')", colour.c_str());
        return false;
    }
    std::string where;
    const Snap snap = game::Compare(MS::Screen(), "apply", where);
    if (snap == Snap::Unread) {
        Finish(RV::Outcome::Invalid, "the game's settings could not be read at Apply");
        return false;
    }
    if (snap == Snap::Changed) {
        FinishF(RV::Outcome::Fail, "the game's settings CHANGED at %s by Apply", where.c_str());
        return false;
    }
    g_skinWritesAtApply = MS::Seen().skinWrites;
    g_colourSet = colour;
    return true;
}

// What a typed text must have left once committed: the row's handler fired, the combo shows the preset the text names (the one it
// showed when the text is no colour), the exact row shows the text and stages it.
void JudgeTyped() {
    const MS::Counts seen = MS::Seen();
    if (seen.lastChanged != CR::rows::nick_color.row) {
        FinishF(RV::Outcome::Invalid, "the %s row's handler fired after the exact name colour was typed, not the name colour's",
                seen.lastChanged ? seen.lastChanged->key : "?");
        return;
    }
    std::string combo, text, staged;
    if (!MS::WidgetValue(CR::rows::nick_color.row, combo) || !MS::WidgetValue(CR::rows::nick_color.row, text, 1)) {
        Finish(RV::Outcome::Invalid, "the name colour widgets could not be read after the typing");
        return;
    }
    const std::string typed = calls::Narrow(TypedFor(g_press));
    const char* wantCombo = g_press == Press::TypeStage ? kStagePreset : kGoodPreset;
    const bool has = MS::Staged(CR::rows::nick_color.row, staged, 1);
    if (combo != wantCombo || text != typed || !has || staged != typed) {
        FinishF(RV::Outcome::Fail, "after typing %s the combo shows '%s' (wanted '%s'), the exact row shows '%s' and stages '%s'",
                typed.c_str(), combo.c_str(), wantCombo, text.c_str(), has ? staged.c_str() : "nothing");
        return;
    }
    UE_LOGI("%s: profile: typed %s: the combo shows %s and the exact row staged the text", kTag, typed.c_str(), combo.c_str());
}

// What an Apply of a typed colour must have left: the good one is in the config row and the exact row shows it; the invalid one was
// refused, the row and the exact row hold the colour of the Apply before.
void JudgeColourApply() {
    const std::string colour = CF::ResolveString(CR::rows::nick_color);
    std::string text;
    if (!MS::WidgetValue(CR::rows::nick_color.row, text, 1)) {
        Finish(RV::Outcome::Invalid, "the exact name colour widget could not be read after Apply");
        return;
    }
    const std::string good = calls::Narrow(kGoodHex);
    const bool wrote = g_press == Press::ApplyGood;
    if ((wrote ? colour.empty() || colour == g_colourSet : colour != g_colourSet) || text != good) {
        FinishF(RV::Outcome::Fail, "after Apply of the %s colour the config row holds '%s' (it held '%s') and the exact row shows '%s'",
                wrote ? "typed" : "invalid", colour.c_str(), g_colourSet.c_str(), text.c_str());
        return;
    }
    g_colourSet = colour;
}

// What Reset must have left: the game's Reset asks nothing of the skin and the colour, which are the player's.
void JudgeReset() {
    if (LB::LocalSkinNameCopy() != g_applied || coop::config::ReadPlayerSkin() != g_applied ||
        CF::ResolveString(CR::rows::nick_color) != g_colourSet) {
        FinishF(RV::Outcome::Fail, "Reset changed what the player chose: the local body wears '%s' (Apply set %s), the colour row holds '%s' "
                "(Apply set '%s')", LB::LocalSkinNameCopy().c_str(), g_applied.c_str(), CF::ResolveString(CR::rows::nick_color).c_str(),
                g_colourSet.c_str());
    }
}

// Back's end, decided at the Back event: nothing was asked of the local body, the ini holds the skin and the colour Apply wrote.
void JudgeBack() {
    if (MS::Seen().skinWrites != g_skinWritesAtApply || LB::LocalSkinNameCopy() != g_applied || coop::config::ReadPlayerSkin() != g_applied ||
        CF::ResolveString(CR::rows::nick_color) != g_colourSet) {
        FinishF(RV::Outcome::Fail,
                "Back left a change: the local body wears '%s' and the ini holds '%s', Apply had set %s; the colour row holds '%s', Apply had "
                "set '%s'", LB::LocalSkinNameCopy().c_str(), coop::config::ReadPlayerSkin().c_str(), g_applied.c_str(),
                CF::ResolveString(CR::rows::nick_color).c_str(), g_colourSet.c_str());
        return;
    }
    Finish(RV::Outcome::Pass,
           "the Profile area folded and opened again by its header and the section followed by the area's event; "
           "the skin pictures of every usable skin were baked and kept; the skin list opened under the row with a posted click and a "
           "pick staged; a name colour preset staged its exact row; Apply made the local body wear the skin and the ini hold it, set "
           "the name colour and left the game's settings as they were; a typed preset selected its combo row and Apply wrote it; an "
           "invalid colour was refused at Apply; Reset kept the skin and the colour; Back after another pick and a typed colour "
           "wrote nothing");
}

}  // namespace coop::dev::mod_settings_drill::detail::profile
