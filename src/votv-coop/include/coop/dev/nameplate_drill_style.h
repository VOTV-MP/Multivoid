// coop/dev/nameplate_drill_style.h -- [dev] the styles arm of the nameplate drill (ini nameplate_drill=styles): what the plate over
// client 1 holds for each style the viewer can pick, read from the widgets the composer made.
//
// After the stage, with the host's head still, the host walks twelve entries twice: the four presets, custom (every element on,
// the health a bar), unknown_health (custom with a health row no parser knows: Minimal's hurt health, never a blank), and six
// custom entries for the health's place, place_above to place_stats_once_hurt, whose lines are also judged by their rects (CheckLayout
// in nameplate_drill_detail.h). Each entry: rows written, the event (the plate rebuilt to that spec, laid out, caught up, the head
// still), the plate judged, nameplate_<entry>.png. Over the first entry's plate the style Off is then set: the plate leaves the
// viewport, and with that style set again it stands again; a plate that does neither ends the run in FAIL there. The host's cue
// then makes client 1 hold 35 health, 62 hunger and 80 sleep, and the same entries are judged again (numbers, health colour) once
// the hurt flash was seen and is over: nameplate_<entry>_hurt.png.
// Last, the red inside the run: unknown_health with the parser answering `off`, which the same check must refuse. A failed entry
// logs its line and the walk goes on; one verdict, `rig: VERDICT nameplate-styles PASS|FAIL|INVALID`. Every outcome puts the rows
// and seams back. The same Check serves the green arm with the viewer's own spec. Game thread.

#pragma once

#include "coop/player/plate_style.h"
#include "ui/nameplate_widget.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace coop::net { class Session; }

namespace coop::dev::nameplate_drill_style {

// The host's cue to client 1: the chat line it sees, and the health client 1 then holds.
inline constexpr std::string_view kHurtCue = "[nameplate-drill] host hurt";
inline constexpr int kHurtPct = 35;
// The hunger and sleep client 1 sets with it, in the HUD's own numbers: values no default holds, so the plate's stat numbers
// are judged against what was set and not against the snapshot they were written from.
inline constexpr int kHurtFoodPct = 62;
inline constexpr int kHurtSleepPct = 80;

// Host: whether the plate has caught up with the snapshot's health, so a reading is of this health.
bool CaughtUp(const ui::nameplate_widget::Parts& parts, int healthPct);

// Host: the plate compared with what `expected` names, at `healthPct`, `foodPct` and `sleepPct` (the stat numbers may differ from
// them by `statTol`, the game's own drain between the set and the read), its away mark shown exactly when `away`, the player's
// pose. The rows must read as `expected` too. True when it holds; false with the first difference in `why`. Invalid (false,
// `invalid` set) when a text or a visibility could not be read.
bool Check(const ui::nameplate_widget::Parts& parts, const coop::plate_style::PlateSpec& expected, int healthPct, int foodPct,
           int sleepPct, bool away, bool& invalid, char* why, size_t whyLen, int statTol);

// Host: Check without the rows' compare: the plate's own elements only.
bool CheckElements(const ui::nameplate_widget::Parts& parts, const coop::plate_style::PlateSpec& expected, int healthPct, int foodPct,
                   int sleepPct, bool away, bool& invalid, char* why, size_t whyLen, int statTol);

// Host: the colour the health text holds against `spec`'s colour at `healthPct`, within the 8-bit rounding of a colour written
// through sRGB; the sticks' closing bracket is the lit colour too. A bar is not judged: no reader returns an image's tint.
bool CheckColour(const ui::nameplate_widget::Parts& parts, const coop::plate_style::PlateSpec& spec, int healthPct, bool& invalid,
                 char* why, size_t whyLen);

enum class Run { Going, Pass, Fail, Invalid };

// Host, once per tick while the styles pass runs (the stage is over and the plate is on screen). Going until the verdict is known;
// then `why` holds its reason (every failed style, or what could not be judged, or the summary).
Run StylesTick(uint64_t nowMs, std::string& why);

// Host, on every outcome: the rows the pass wrote go back to their defaults and the seams off. A no-op when it wrote nothing.
void StylesEnd();

// Client: sets its own health, hunger and sleep to kHurtPct, kHurtFoodPct and kHurtSleepPct once the host's cue is in its chat
// feed. Judges nothing.
void TickClient(coop::net::Session& session);

}  // namespace coop::dev::nameplate_drill_style
