// ui/nameplate_widget.h -- the nameplate above each remote player, as the game's own UMG: one UserWidget per peer slot on
// the viewport, placed at the head the snapshot projected.
//
// The facts come from coop::nameplate (its Update projects each puppet's head, the distance fade and scale, the
// occlusion, the vitals, the ping, the voice icon, the nick colour); this module is the view of them. What a plate is made of
// is the viewer's style (coop/player/plate_style, the plate style rows), composed by ui/nameplate_compose; this module owns
// the lifecycle: a plate is built the first time its slot is on screen (a build that fails is tried again after two
// seconds, and a slot stops after three in a row until the style or the world changes), built again, two a tick, when a
// style row or the plate size row changes to another value (the old plate draws until then), written only where a value
// changed (the position when its point is more than 0.6 px from the pixel it stands on, the distance scale in steps),
// collapsed when it has nothing to show, and dropped with the world it was built in, which the world identity
// announces. The screen's edges hold the plate by its body; a chat bubble holds itself, moved sideways or under the
// body, and never moves the plate. GAME THREAD only.

#pragma once

#include "coop/player/plate_style.h"

#include <cstdint>

namespace ui::nameplate_widget {

// The room a plate and its bubble keep from the viewport's edges, in window pixels, like the positions it holds.
inline constexpr float kMarginPx = 6.f;

// Brings every plate to the snapshot coop::nameplate::Update just published. Called from the frame tail right after Update.
void Tick();

// A frame without a tick, after coop::nameplate::PlaceShown: each plate that is built and shown is moved to its point,
// and nothing else of it changes. A plate whose head left the view stays where it was until Tick hides it.
void Place();

// [dev] The widgets of one slot's plate, for the nameplate drill to read what the engine holds. A part the style does not name
// is null. `healthApplied` is the health the plate last wrote to its health element (-1 before the first write), and
// `shownTicks` counts the ticks the plate has been placed and visible since it was built.
struct Parts {
    void*    root = nullptr;
    void*    body = nullptr;         // every line but the chat bubble
    void*    bubble = nullptr;       // the chat bubble's holder, collapsed while there is none
    void*    nick = nullptr;
    void*    ping = nullptr;
    void*    backdrop = nullptr;
    void*    voice = nullptr;
    void*    awayBox = nullptr;      // the away mark's size box, collapsed while the player is not away
    void*    away = nullptr;         // its image
    void*    healthBox = nullptr;   // the health element's container: collapsed while "hurt" shows nothing
    void*    healthText = nullptr;   // the number, or the opening bracket and the lit sticks
    void*    healthClose = nullptr;  // the sticks' closing bracket
    void*    healthHeart = nullptr;  // the heart before the number, in the stats row
    void*    nameRow = nullptr;      // the name line (the away mark, the name, the ping, the voice icon)
    void*    stats = nullptr;        // the stats row
    void*    barFill = nullptr;      // the bar's fill, a size box whose width override is the health
    void*    foodText = nullptr;
    void*    sleepText = nullptr;
    coop::plate_style::PlateSpec spec;   // the spec the plate was built from
    int      healthApplied = -1;
    float    scale = -1.f;           // the render scale last written
    uint32_t shownTicks = 0;
};
// False when the slot has no live plate. Game thread.
bool PartsOf(int slot, Parts& out);

// [dev] A head point and distance scale of the nameplate drill's own for one slot's plate, in place of what the snapshot
// projected: the plate is drawn as if the head stood there, in view. The caller owns the value and may move it while it is set;
// nullptr gives the plate back to the snapshot. Game thread.
struct DevHead {
    int   slot = -1;
    float x = 0.f, y = 0.f, scale = 1.f;
};
void DevSetHead(const DevHead* head);

// [dev] Where a slot's plate was last put, for the tick probe to set beside the head it projects now.
struct Placement {
    float writtenX = 0.f, writtenY = 0.f;  // the position last written, in viewport pixels
    float heldX = 0.f, heldY = 0.f;        // the asked point after the hold that keeps a plate on the screen, rounded as written
    bool  shown = false;                   // on the viewport and visible
};
// `x`, `y` are a head's projection. False when the slot has no live plate, none was placed yet or the viewport's size is
// not to be had. Changes nothing. Game thread.
bool PlacementOf(int slot, float x, float y, Placement& out);

}  // namespace ui::nameplate_widget
