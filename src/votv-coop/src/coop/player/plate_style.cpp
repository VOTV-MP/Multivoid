// coop/player/plate_style.cpp -- see coop/player/plate_style.h.

#include "coop/player/plate_style.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include <cstring>
#include <iterator>
#include <string>

namespace coop::plate_style {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;

constexpr const char* kPresetNames[kPresetCount] = {"minimal", "hud", "terminal", "classic", "custom", "off"};
constexpr const char* kFaceNames[] = {"ui", "terminal"};
constexpr const char* kNameColourNames[] = {"own", "white"};
constexpr const char* kHealthNames[] = {"off", "number", "hurt", "sticks", "bar"};
constexpr const char* kColourNames[] = {"ramp", "red", "greenred"};
constexpr const char* kPlaceNames[] = {"above", "below", "under_stats", "stats"};
constexpr const char* kBackdropNames[] = {"off", "box"};

// The index of `token` among `names`, or -1 for a null or unknown token.
template <size_t N>
int IndexOf(const char* token, const char* const (&names)[N]) {
    if (!token) return -1;
    for (size_t i = 0; i < N; ++i)
        if (std::strcmp(token, names[i]) == 0) return static_cast<int>(i);
    return -1;
}

// A flag's token: 1/0, and the words the config's flag reader takes.
int FlagIndex(const char* token) {
    if (!token) return -1;
    for (const char* t : {"1", "true", "yes", "on"})
        if (std::strcmp(token, t) == 0) return 1;
    for (const char* t : {"0", "false", "no", "off"})
        if (std::strcmp(token, t) == 0) return 0;
    return -1;
}

const PlateSpec kTable[kPresetCount] = {
    // Minimal: the name, and health only while hurt.
    {Face::Ui, true, false, Health::Hurt, Colours::Ramp, false, false, true, true, false},
    // HUD stats: the health number in the fixed red, with hunger and sleep.
    {Face::Ui, true, false, Health::Number, Colours::Red, true, true, true, true, false},
    // Terminal: the game's terminal face on its dark box, white, with ping and ten sticks.
    {Face::Terminal, false, true, Health::Sticks, Colours::Ramp, false, false, true, true, true},
    // Classic bar: a framed bar in green, yellow and red.
    {Face::Ui, true, false, Health::Bar, Colours::GreenRed, false, false, true, true, false},
    // Custom's own defaults are Minimal's values.
    {Face::Ui, true, false, Health::Hurt, Colours::Ramp, false, false, true, true, false},
    // Off draws no plate; its entry is Minimal's values.
    {Face::Ui, true, false, Health::Hurt, Colours::Ramp, false, false, true, true, false},
};

// Each element's one row, in Element order: a choice among tokens or a flag.
constexpr const CR::FailClosedEnumRow* kEnumRows[] = {
    &CR::rows::ui_plate_name_font,      &CR::rows::ui_plate_name_colour, nullptr, &CR::rows::ui_plate_health,
    &CR::rows::ui_plate_health_place,   &CR::rows::ui_plate_health_colours, nullptr, nullptr,
    nullptr,                            nullptr,                         &CR::rows::ui_plate_backdrop, nullptr};
constexpr const CR::FlagRow* kFlagRows[] = {
    nullptr,                  nullptr,                   &CR::rows::ui_plate_ping,  nullptr,
    nullptr,                  nullptr,                   &CR::rows::ui_plate_hunger, &CR::rows::ui_plate_sleep,
    &CR::rows::ui_plate_voice, &CR::rows::ui_plate_bubble, nullptr,                   &CR::rows::ui_plate_away};

// A sized array would leave a missed entry a silent null.
constexpr bool OneRowEach() {
    for (int e = 0; e < kElementCount; ++e)
        if ((kEnumRows[e] == nullptr) == (kFlagRows[e] == nullptr)) return false;
    return true;
}
static_assert(std::size(kEnumRows) == kElementCount && std::size(kFlagRows) == kElementCount && OneRowEach(),
              "every element has exactly one row");

}  // namespace

const char* PresetToken(PresetId id) {
    const int i = static_cast<int>(id);
    return i >= 0 && i < kPresetCount ? kPresetNames[i] : kPresetNames[0];
}

bool ParsePreset(const char* token, PresetId& out) {
    const int i = IndexOf(token, kPresetNames);
    if (i < 0) return false;
    out = static_cast<PresetId>(i);
    return true;
}

const PlateSpec& Preset(PresetId id) {
    const int i = static_cast<int>(id);
    return kTable[i >= 0 && i < kPresetCount ? i : 0];
}

const char* ElementToken(const PlateSpec& s, Element e) {
    switch (e) {
        case Element::NameFont:      return kFaceNames[static_cast<int>(s.nameFace)];
        case Element::NameColour:    return kNameColourNames[s.nameOwnColour ? 0 : 1];
        case Element::Ping:          return s.ping ? "1" : "0";
        case Element::Health:        return kHealthNames[static_cast<int>(s.health)];
        case Element::HealthPlace:   return kPlaceNames[static_cast<int>(s.place)];
        case Element::HealthColours: return kColourNames[static_cast<int>(s.colours)];
        case Element::Hunger:        return s.hunger ? "1" : "0";
        case Element::Sleep:         return s.sleep ? "1" : "0";
        case Element::Voice:         return s.voice ? "1" : "0";
        case Element::Bubble:        return s.bubble ? "1" : "0";
        case Element::Backdrop:      return kBackdropNames[s.backdrop ? 1 : 0];
        case Element::Away:          return s.away ? "1" : "0";
    }
    return "";
}

// The nameplate drill's seams (plate_style.h): off outside the drill.
static bool g_refuseHealthRead = false;
static bool g_parseUnknownAsOff = false;

bool SetElement(PlateSpec& s, Element e, const char* token) {
    const PlateSpec& min = kTable[static_cast<int>(PresetId::Minimal)];
    int i = -1;
    switch (e) {
        case Element::NameFont:
            i = IndexOf(token, kFaceNames);
            s.nameFace = i < 0 ? min.nameFace : static_cast<Face>(i);
            break;
        case Element::NameColour:
            i = IndexOf(token, kNameColourNames);
            s.nameOwnColour = i < 0 ? min.nameOwnColour : i == 0;
            break;
        case Element::Ping:
            i = FlagIndex(token);
            s.ping = i < 0 ? min.ping : i == 1;
            break;
        case Element::Health:
            i = IndexOf(token, kHealthNames);
            s.health = i < 0 ? (g_parseUnknownAsOff ? Health::Off : min.health) : static_cast<Health>(i);
            break;
        case Element::HealthPlace:
            i = IndexOf(token, kPlaceNames);
            s.place = i < 0 ? min.place : static_cast<Place>(i);
            break;
        case Element::HealthColours:
            i = IndexOf(token, kColourNames);
            s.colours = i < 0 ? min.colours : static_cast<Colours>(i);
            break;
        case Element::Hunger:
            i = FlagIndex(token);
            s.hunger = i < 0 ? min.hunger : i == 1;
            break;
        case Element::Sleep:
            i = FlagIndex(token);
            s.sleep = i < 0 ? min.sleep : i == 1;
            break;
        case Element::Voice:
            i = FlagIndex(token);
            s.voice = i < 0 ? min.voice : i == 1;
            break;
        case Element::Bubble:
            i = FlagIndex(token);
            s.bubble = i < 0 ? min.bubble : i == 1;
            break;
        case Element::Backdrop:
            i = IndexOf(token, kBackdropNames);
            s.backdrop = i < 0 ? min.backdrop : i == 1;
            break;
        case Element::Away:
            i = FlagIndex(token);
            s.away = i < 0 ? min.away : i == 1;
            break;
    }
    return i >= 0;
}

PlateSpec FromTokens(PresetId preset, const char* const tokens[kElementCount]) {
    if (preset != PresetId::Custom) return Preset(preset);
    PlateSpec spec = Preset(PresetId::Minimal);
    for (int e = 0; e < kElementCount; ++e) SetElement(spec, static_cast<Element>(e), tokens ? tokens[e] : nullptr);
    return spec;
}

namespace {

// A fail-closed row's token; false when a layer holds a value the reader refuses (the element then takes Minimal's).
bool ReadToken(const CR::FailClosedEnumRow& row, std::string& out) {
    return CF::ResolveFailClosed(row, out) == CF::FailClosedRead::Value;
}

}  // namespace

PresetId DefaultPreset() {
    PresetId id{};
    ParsePreset(CR::rows::ui_plate_preset.row->defS, id);   // the selftest holds that the row's token parses
    return id;
}

PresetId CurrentPreset() {
    std::string preset;
    PresetId id = DefaultPreset();
    if (ReadToken(CR::rows::ui_plate_preset, preset)) ParsePreset(preset.c_str(), id);
    return id;
}

PlateSpec Current() {
    const PresetId id = CurrentPreset();
    if (id != PresetId::Custom) return Preset(id);

    std::string tok[kElementCount];
    const char* ptr[kElementCount] = {};
    for (int e = 0; e < kElementCount; ++e) {
        if (kEnumRows[e]) {
            const bool refused = g_refuseHealthRead && e == static_cast<int>(Element::Health);
            if (!refused && ReadToken(*kEnumRows[e], tok[e])) ptr[e] = tok[e].c_str();
        } else {
            ptr[e] = CF::ResolveFlag(*kFlagRows[e]) ? "1" : "0";
        }
    }
    return FromTokens(PresetId::Custom, ptr);
}

void DevRefuseHealthRead(bool on) { g_refuseHealthRead = on; }
void DevParseUnknownAsOff(bool on) { g_parseUnknownAsOff = on; }

Place EffectivePlace(const PlateSpec& spec) {
    const bool narrow = spec.health == Health::Number || spec.health == Health::Hurt;
    return spec.place == Place::Stats && !narrow ? Place::Below : spec.place;
}

uint32_t HealthRgb(Colours colours, int pct) {
    if (colours == Colours::Red) return 0xD23C32;
    const bool green = colours == Colours::GreenRed;
    if (pct >= 60) return green ? 0x3CB043 : 0xFFFFFF;
    if (pct >= 30) return green ? 0xE8C547 : 0xE8A04A;
    return 0xD23C32;
}

uint32_t StatRgb(Stat stat) {
    switch (stat) {
        case Stat::Hunger: return 0x874E2A;
        case Stat::Sleep:  return 0x4969A9;
        case Stat::Ping:   return 0x9E9EA4;
    }
    return 0xFFFFFF;
}

int Sticks(int pct, bool alive) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    int lit = (pct + 5) / 10;
    if (alive && pct > 0 && lit < 1) lit = 1;
    return lit;
}

}  // namespace coop::plate_style
