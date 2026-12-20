// coop/dev/nameplate_drill_detail.h -- what the nameplate drill's two files share: the reading of client 1's plate, the position checks
// and the picture; defined in nameplate_drill.cpp. A private header of coop/dev/nameplate_drill*.cpp (src tree). Game thread only.

#pragma once

#include "coop/player/nameplate.h"
#include "coop/player/plate_style.h"
#include "ue_wrap/core/types.h"
#include "ui/nameplate_widget.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::dev::nameplate_drill::detail {

constexpr int kSlot = 1;          // the client's slot on the host
constexpr int kStillTicks = 3;    // consecutive ticks the projected head must stand within a pixel before a plate is judged
constexpr uint32_t kPresentedTicks = 3;   // ticks a plate has been shown before it is judged: the window's picture is frames behind the widget

// What one reading holds of the plate: where Slate laid it out (absolute desktop space) and the same rect in viewport pixels.
struct Reading {
    ue_wrap::FVector2D viewport{}, absTopLeft{}, absSize{}, pixTopLeft{}, pixSize{};
    float dpi = -1.f;
    uint8_t vis = 0;
};

// NotLaidOut while Slate holds no geometry for the plate (a collapsed or just-added widget has none); Unreadable when the geometry
// exists and a read of its viewport pixels failed, which waiting does not change.
enum class Seen { NotLaidOut, Unreadable, Ok };

// Game ticks this drill has run: the frame number of a reading and of its picture.
uint64_t TickCount();

// Client 1's plate in the host's snapshot, wherever it is; null when the snapshot has none.
const coop::nameplate::Plate* SlotPlate();

// The same plate when it is on screen and its head is well inside the view; null otherwise.
const coop::nameplate::Plate* PlateInView();

// The projected head has stood within a pixel for kStillTicks ticks running. The plate's rect is the last frame's layout and the head
// this frame's, so a plate is judged only while the view stands still (the host moves by its teleport for some ticks after it).
bool HeadStill();

// Once per host tick, first: counts the tick and follows the projected head for HeadStill.
void TrackHead();

Seen ReadPlate(const ui::nameplate_widget::Parts& parts, Reading& r);

// One line with everything a verdict stands on.
void LogReading(const char* which, const coop::nameplate::Plate& pl, const Reading& r);

// A picture of the window, <name>.png in the screenshots folder, with its marker.
void ShootNamed(const std::string& name);

// The checks that hold for every style: on the viewport, visible, the nick the peer's, the rect's centre within 40 px of the head's x
// and its bottom no lower than 4 px under the head. False with the first failing one in `why`; `invalid` when a read failed.
bool JudgePosition(const coop::nameplate::Plate& pl, const ui::nameplate_widget::Parts& parts, const Reading& r, bool& invalid, char* why,
                   size_t whyLen);


// Where the lines of the plate stand for the health's place in `spec` (plate_style::EffectivePlace), judged by the rects the engine
// holds. Above, below and under the stats: the order of the name line, the health line and the stats row from top to bottom (the
// bar and the sticks keep their own line whatever the place). With the stats: the heart, the number, hunger and sleep from left to
// right on one line, or, with the health collapsed (hurt at full health), the heart and the number gone together and hunger first.
// Every line is centred on the plate within 2 px. False with the first difference in `why`; `invalid` when a rect could not be read.
bool CheckLayout(const ui::nameplate_widget::Parts& parts, const coop::plate_style::PlateSpec& spec, bool& invalid, char* why,
                 size_t whyLen);

}  // namespace coop::dev::nameplate_drill::detail
