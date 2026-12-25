// coop/player/plate_style_selftest.cpp -- the un-gated selftest of the plate spec, run once per process (shape:
// coop/player/hand_history_selftest.cpp). No engine, no wire and no row read: the preset tables, the fail-closed parse, the
// stick count and the health ramps, each on pinned values.
//
// Red arm: with the dev row selftest_break_plate_style the Terminal preset's health token is changed before the round trip,
// so the check that compares the parse with the table fails and the run must fail.

#include "coop/player/plate_style.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

#include <mutex>
#include <string>

namespace coop::plate_style {
namespace {

struct Tally {
    int pass = 0;
    int total = 0;
    void operator()(bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("plate_style selftest FAIL: %s", what);
    }
};

// The tokens of a spec, one per element, as the rows would hold them.
void TokensOf(const PlateSpec& spec, const char* (&out)[kElementCount]) {
    for (int e = 0; e < kElementCount; ++e) out[e] = ElementToken(spec, static_cast<Element>(e));
}

void RunPresets(Tally& check, bool breakIt) {
    const PlateSpec& min = Preset(PresetId::Minimal);
    check(min.nameFace == Face::Ui && min.nameOwnColour && !min.ping && min.health == Health::Hurt &&
              min.colours == Colours::Ramp && !min.hunger && !min.sleep && !min.backdrop,
          "Minimal is not ui, own, hurt, ramp, no stats, no ping, no backdrop");
    const PlateSpec& hud = Preset(PresetId::Hud);
    check(hud.health == Health::Number && hud.colours == Colours::Red && hud.hunger && hud.sleep && !hud.ping && !hud.backdrop,
          "HUD stats is not number, red, hunger and sleep");
    const PlateSpec& term = Preset(PresetId::Terminal);
    check(term.nameFace == Face::Terminal && !term.nameOwnColour && term.health == Health::Sticks &&
              term.colours == Colours::Ramp && term.ping && term.backdrop && !term.hunger && !term.sleep,
          "Terminal is not terminal, white, sticks, ramp, ping, box");
    const PlateSpec& classic = Preset(PresetId::Classic);
    check(classic.health == Health::Bar && classic.colours == Colours::GreenRed && !classic.ping && !classic.backdrop,
          "Classic bar is not bar, greenred");
    for (int p = 0; p < kPresetCount; ++p) {
        const PlateSpec& s = Preset(static_cast<PresetId>(p));
        check(s.voice && s.bubble && s.away, "a preset has the voice icon, the bubble or the away mark off");
    }

    // A preset's tokens, read back as Custom's rows, give the same spec.
    for (int p = 0; p < kPresetCount; ++p) {
        const PlateSpec& s = Preset(static_cast<PresetId>(p));
        const char* tokens[kElementCount];
        TokensOf(s, tokens);
        if (breakIt && p == static_cast<int>(PresetId::Terminal)) tokens[static_cast<int>(Element::Health)] = "bar";
        check(FromTokens(PresetId::Custom, tokens) == s, "a preset's tokens do not read back as the same spec");
    }
    const char* none[kElementCount] = {};
    check(FromTokens(PresetId::Terminal, none) == term, "a preset other than Custom reads a token");

    PresetId id = PresetId::Custom;
    for (int p = 0; p < kPresetCount; ++p)
        check(ParsePreset(PresetToken(static_cast<PresetId>(p)), id) && id == static_cast<PresetId>(p),
              "a preset's token does not parse back to it");
    check(ParsePreset("off", id) && id == PresetId::Off, "off does not parse");
    check(static_cast<int>(PresetId::Off) == kPresetCount - 1 && std::string(PresetToken(PresetId{})) == "minimal",
          "off is not last, or the first preset is not minimal");
    check(ParsePreset("classic", id) && id == PresetId::Classic, "classic does not parse");
    check(!ParsePreset("bogus", id) && id == PresetId::Classic, "an unknown preset parsed or touched the out");
    check(!ParsePreset(nullptr, id), "a null preset parsed");
}

void RunFailClosed(Tally& check) {
    const PlateSpec& min = Preset(PresetId::Minimal);
    const char* tokens[kElementCount] = {"bogus", "bogus", "maybe", "bogus", "bogus", "bogus", "maybe", "maybe", "maybe", "maybe", "bogus", "maybe"};
    check(FromTokens(PresetId::Custom, tokens) == min, "an unknown token in every row is not Minimal's spec");
    PlateSpec s = Preset(PresetId::Terminal);
    check(!SetElement(s, Element::Health, "bogus") && s.health == Health::Hurt, "an unknown health did not fall to hurt");
    check(!SetElement(s, Element::Voice, nullptr) && s.voice, "a null voice token did not fall to Minimal's on");
    check(SetElement(s, Element::Away, "0") && !s.away, "the away token 0 did not parse");
    check(!SetElement(s, Element::Away, "maybe") && s.away, "an unknown away token did not fall to Minimal's on");
    check(SetElement(s, Element::Ping, "0") && !s.ping, "a flag token 0 did not parse");
    check(SetElement(s, Element::Backdrop, "box") && s.backdrop, "the backdrop token box did not parse");
    check(!SetElement(s, Element::HealthPlace, "bogus") && s.place == Place::Below, "an unknown health place did not fall to below");
    check(!SetElement(s, Element::HealthPlace, nullptr) && s.place == Place::Below, "a null health place did not fall to below");
    const char* const placeTokens[] = {"above", "below", "under_stats", "stats"};
    for (int p = 0; p < 4; ++p) {
        check(SetElement(s, Element::HealthPlace, placeTokens[p]) && s.place == static_cast<Place>(p), "a health place token did not parse");
        check(std::string(ElementToken(s, Element::HealthPlace)) == placeTokens[p], "a health place token did not round trip");
    }
    check(Preset(PresetId::Hud).place == Place::Below && Preset(PresetId::Terminal).place == Place::Below &&
              Preset(PresetId::Classic).place == Place::Below && Preset(PresetId::Minimal).place == Place::Below,
          "a preset does not hold the health below the name");
    s.place = Place::Stats;
    s.health = Health::Bar;
    check(EffectivePlace(s) == Place::Below, "stats with a bar did not stand below the name");
    s.health = Health::Sticks;
    check(EffectivePlace(s) == Place::Below, "stats with sticks did not stand below the name");
    s.health = Health::Hurt;
    check(EffectivePlace(s) == Place::Stats, "stats with a number when hurt did not stay in the stats row");
}

void RunSticks(Tally& check) {
    check(Sticks(0, true) == 0, "sticks at 0 are not 0");
    check(Sticks(4, true) == 1, "sticks at 4 are not 1");
    check(Sticks(4, false) == 0, "sticks at 4 of a dead player are not 0");
    check(Sticks(5, true) == 1, "sticks at 5 are not 1");
    check(Sticks(35, true) == 4, "sticks at 35 are not 4");
    check(Sticks(100, true) == 10, "sticks at 100 are not 10");
    check(Sticks(250, true) == 10 && Sticks(-5, true) == 0, "sticks are not clamped to 0..10");
}

void RunColours(Tally& check) {
    check(HealthRgb(Colours::Ramp, 100) == 0xFFFFFF && HealthRgb(Colours::Ramp, 60) == 0xFFFFFF, "ramp is not white from 60");
    check(HealthRgb(Colours::Ramp, 59) == 0xE8A04A && HealthRgb(Colours::Ramp, 30) == 0xE8A04A, "ramp is not orange from 30");
    check(HealthRgb(Colours::Ramp, 29) == 0xD23C32 && HealthRgb(Colours::Ramp, 0) == 0xD23C32, "ramp is not red below 30");
    check(HealthRgb(Colours::Red, 100) == 0xD23C32 && HealthRgb(Colours::Red, 35) == 0xD23C32, "the fixed red moves with health");
    check(HealthRgb(Colours::GreenRed, 60) == 0x3CB043 && HealthRgb(Colours::GreenRed, 59) == 0xE8C547 &&
              HealthRgb(Colours::GreenRed, 29) == 0xD23C32,
          "the classic ramp edges are wrong");
    check(StatRgb(Stat::Hunger) == 0x874E2A && StatRgb(Stat::Sleep) == 0x4969A9 && StatRgb(Stat::Ping) == 0x9E9EA4,
          "a stat tint is wrong");
}

bool RunSelftestBody() {
    Tally check;
    const bool breakIt = coop::config::ResolveFlag(coop::config_registry::rows::selftest_break_plate_style);
    RunPresets(check, breakIt);
    RunFailClosed(check);
    RunSticks(check);
    RunColours(check);
    if (check.pass == check.total) {
        UE_LOGI("plate_style selftest: ALL PASS (%d checks)", check.total);
        return true;
    }
    UE_LOGE("plate_style selftest: %d/%d checks passed", check.pass, check.total);
    return false;
}

}  // namespace

// Once per process: a later call returns the first run's verdict without output.
bool RunSelftest() {
    static std::once_flag ran;
    static bool verdict = false;
    std::call_once(ran, [] { verdict = RunSelftestBody(); });
    return verdict;
}

}  // namespace coop::plate_style
