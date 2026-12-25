// coop/player/plate_style.h -- what a viewer's floating plate over another player is made of, as a value.
//
// A PlateSpec names the elements of one plate: the name's face and colour, the ping, how health is shown and in which
// colours, hunger, sleep, the voice icon, the chat bubble and the backdrop. Four presets (Minimal, HUD stats, Terminal,
// Classic bar) are fixed tables; Custom reads its own rows, `ui.plate.*`; Off draws no plate at all, so its spec is never
// asked for one. The spec is read when the plates are built and again when one of its rows changes, never per frame. Every
// row is fail-closed: a token no parser knows is Minimal's value for that element, never a blank. Pure data and arithmetic:
// no engine call (ui/nameplate_compose draws it).

#pragma once

#include <cstdint>

namespace coop::plate_style {

// Off stands last: it is no look of its own. The default style is the row's (DefaultPreset), not a place in this list.
enum class PresetId : uint8_t { Minimal, Hud, Terminal, Classic, Custom, Off };
inline constexpr int kPresetCount = 6;

enum class Face : uint8_t { Ui, Terminal };
enum class Health : uint8_t { Off, Number, Hurt, Sticks, Bar };
enum class Colours : uint8_t { Ramp, Red, GreenRed };
enum class Stat : uint8_t { Hunger, Sleep, Ping };
// Where the health element stands: on its own line above the name or below it, on its own line under the hunger and sleep row,
// or inside that row (the number, or the number when hurt: a heart and the number first, like its neighbours).
enum class Place : uint8_t { Above, Below, UnderStats, Stats };

// The twelve elements Custom has a row for, in the order of the settings section, except Away: last here, after the voice
// icon there.
enum class Element : uint8_t { NameFont, NameColour, Ping, Health, HealthPlace, HealthColours, Hunger, Sleep, Voice, Bubble, Backdrop, Away };
inline constexpr int kElementCount = 12;

struct PlateSpec {
    Face    nameFace = Face::Ui;
    bool    nameOwnColour = true;    // the peer's own pick; false = white
    bool    ping = false;
    Health  health = Health::Hurt;
    Colours colours = Colours::Ramp;
    bool    hunger = false;
    bool    sleep = false;
    bool    voice = true;
    bool    bubble = true;
    bool    backdrop = false;
    // Last two: the preset tables name the fields above in order and take these defaults.
    Place   place = Place::Below;
    bool    away = true;            // the mark before the name of a player who is away (coop/player/away_state)
    bool operator==(const PlateSpec&) const = default;
};

// The preset's token (`minimal` ... `off`) and its parse; false, `out` untouched, for a token that is none of them.
const char* PresetToken(PresetId id);
bool        ParsePreset(const char* token, PresetId& out);

// The table of one preset. Custom's own defaults are Minimal's values, so Custom answers with Minimal's table; Off has no
// look of its own and answers the same.
const PlateSpec& Preset(PresetId id);

// One element's token in a spec: the row's token (a flag is "1" or "0").
const char* ElementToken(const PlateSpec& spec, Element e);

// Sets one element from a row token. An unknown or null token sets Minimal's value for that element and answers false.
bool SetElement(PlateSpec& spec, Element e, const char* token);

// The spec of `preset` with `tokens` as Custom's rows: a preset other than Custom answers its own table and reads no token.
PlateSpec FromTokens(PresetId preset, const char* const tokens[kElementCount]);

// The style the row `ui.plate_preset` defaults to, read from the row: what a value no parser knows reads as too.
PresetId DefaultPreset();

// The preset `ui.plate_preset` holds now; DefaultPreset when a layer holds a value no parser knows. Game thread.
PresetId CurrentPreset();

// The spec the config rows hold now: `ui.plate_preset`, and for `custom` the element rows. Game thread, once per rebuild.
PlateSpec Current();

// [dev] The nameplate drill's seams. The health row reads as unreadable (the state a value no parser knows leaves, which the
// config layer and the rig's --config cannot hold), so Current() takes Minimal's health; and the element parser turns an unknown
// health token into `off`, the mutation the drill's red must catch. Both are off outside the drill.
void DevRefuseHealthRead(bool on);
void DevParseUnknownAsOff(bool on);

// 0xRRGGBB of the health element at `pct` (0..100).
uint32_t HealthRgb(Colours colours, int pct);
// 0xRRGGBB of a stat's tint (hunger, sleep) or of the ping's grey.
uint32_t StatRgb(Stat stat);

// Where the health element really stands: Stats holds only for a number (or a number when hurt); sticks and the bar are too wide
// for the stats row and stand as Below.
Place EffectivePlace(const PlateSpec& spec);

// The lit sticks of ten: round(pct / 10), and at least one while the player is alive with any health left.
int Sticks(int pct, bool alive);

// Runs once per process: the presets against their table, the fail-closed parse, Sticks and the colour ramps. Logs
// ALL PASS or the failing checks; later calls return the first verdict silently.
bool RunSelftest();

}  // namespace coop::plate_style
