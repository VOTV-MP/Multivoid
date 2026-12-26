// ui/nameplate_compose.h -- one floating plate, built and kept up to date from a PlateSpec and the data of a player.
//
// The world plates (ui/nameplate_widget) and the settings preview (ui/mod_settings/mod_settings_nameplates) both call it, so
// the preview is the plate. Build makes the widgets the spec names: the chat bubble over the body, and in the body an optional
// dark box, the name with the away mark before it and the ping and the voice icon after it, the health (a number, ten sticks or
// a framed bar; above or below the name, under the stats, or as a heart and the number first in the stats row), and a row of the
// hunger and sleep stats, in the game's own fonts and icons. Update writes only what changed since its last call, so a steady plate costs
// integer compares. The tree depends on the spec: a spec change is a rebuild, never an Update. GAME THREAD only.

#pragma once

#include "coop/player/plate_style.h"
#include "coop/text/utf8_codec.h"
#include "ui/nameplate_bubble.h"

#include <cstdint>

namespace ui::nameplate_compose {

// A plate over a player, at the size row's 1, is built at this scale. The settings preview has a scale of its own.
inline constexpr float kPlayerPlateScale = 1.25f;

// The cell of the game's emoji sheet drawn before the name of a player who is away: the computer. The sheet is 121 px
// square, its cells 19 px on a pitch of 20 from 1; this is column 3, row 5, as UV corners.
inline constexpr float kAwayU0 = 61.f / 121.f, kAwayV0 = 101.f / 121.f, kAwayU1 = 80.f / 121.f, kAwayV1 = 120.f / 121.f;

// What one plate shows of a player. Plain values: the caller fills it from its own source (the snapshot, or the preview's
// sample).
enum class Voice : uint8_t { Idle, Speaking, Radio, Muted };   // Idle draws nothing; Muted is muted or voice off

struct PlateData {
    const char* nick = "";           // UTF-8
    uint32_t    nickRgb = 0xFFFFFF;  // the player's own pick, 0xRRGGBB (white when none)
    int         pingMs = -1;         // below 0: nothing to show
    int         healthPct = 100;     // 0..100
    bool        alive = true;
    int         foodPct = 100;
    int         sleepPct = 100;
    Voice       voice = Voice::Idle;
    bool        away = false;        // the mark before the name
    bool        flash = false;      // the hurt flash: the name, the ping and the health go red
    bool        occluded = false;    // behind geometry: the name, the ping and the health go grey
};

// The widgets one plate made, and the values last written to them. A widget the spec does not name is null.
struct Composed {
    void* root = nullptr;           // the topmost widget: a vertical box of the chat bubble and the body
    void* body = nullptr;           // every line but the bubble: the backdrop's box, else their vertical box
    void* backdrop = nullptr;
    void* nameRow = nullptr;        // the away mark, the name, the ping and the voice icon
    void* awayBox = nullptr;        // the away mark's size box (collapsed while not away) and its image
    void* away = nullptr;
    void* name = nullptr;
    void* ping = nullptr;
    void* voiceBox = nullptr;       // the voice icon's size box (collapsed while idle) and its image
    void* voice = nullptr;
    void* healthBox = nullptr;      // the health element's container (in the stats row, the heart and the number)
    void* healthHeart = nullptr;    // the heart before the number in the stats row; null elsewhere or with no texture
    void* stats = nullptr;          // the row of hunger and sleep (and the health, placed with them)
    void* healthText = nullptr;     // the number, or the opening bracket and the lit sticks
    void* healthDim = nullptr;      // the unlit sticks
    void* healthClose = nullptr;    // the closing bracket, drawn in the lit colour
    void* barFill = nullptr;        // the bar's fill: a size box whose width is the health
    void* barFillImage = nullptr;
    void* barBack = nullptr;        // the bar's back image
    void* foodText = nullptr;       // the hunger number; its icon is beside it
    void* sleepText = nullptr;
    ui::nameplate_bubble::State bubble;

    coop::plate_style::PlateSpec spec;   // what it was built from
    float scale = 1.f;                   // the size it was built at

    // The last written values; -1 (or empty) = nothing written yet.
    char    nickText[coop::text::kNickBufBytes] = {};
    int32_t nameRgb = -1, pingRgb = -1, healthRgb = -1;
    int     pingMsW = -2, healthPctW = -1, sticksW = -1, foodW = -1, sleepW = -1, voiceDraw = -1;
    int     healthApplied = -1;      // the health the health element was last brought to, whatever its kind
    uint8_t healthVis = 0xFF, voiceVis = 0xFF, awayVis = 0xFF;
};

// Builds the plate of `spec` at `scale` (the 16-unit text and every size times it) in `tree`, the outer of the widgets. The
// topmost widget is `c.root`: added to `parent` when that is a panel, else left for the caller to attach (the world plate
// makes it the root of its widget tree). Everything is reset first. False, with nothing to keep, when a part does not build or
// attach; a missing texture or font is not a failure (the icon stays blank, the face is the UI font).
bool Build(Composed& c, void* tree, void* parent, const coop::plate_style::PlateSpec& spec, float scale);

// Brings the plate to `d`; true when something that changes its size was written (a text, the stat row, the health element's
// visibility, the voice icon, the away mark), so the layout Slate arranged is stale. The spec must be the one Build was given.
bool Update(Composed& c, const PlateData& d);

// [dev] The away drill's seam: Update shows the away mark's box whatever the data says. Off outside the drill.
void DevNeverCollapse(bool on);

}  // namespace ui::nameplate_compose
