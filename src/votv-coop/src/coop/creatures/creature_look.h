// coop/creatures/creature_look.h -- one look of a parked family's row (npc_mirror_families.h): read from the host's
// creature as the number that crosses the wire, and written on a guest's copy from that number. Coop layer; game
// thread.

#pragma once

#include "npc_mirror_families.h"  // Look

#include <cstdint>

namespace coop::creature_look {

// The look's value on `creature`; false when it cannot be read there, or names no asset of `lists` (the creature's
// class's, null when not built). Where a property sits is kept per class and look, so a read after every run looks no
// name up.
bool Read(void* creature, const coop::npc_mirror_brain::Look& look, const coop::creature_show_table::Lists* lists,
          int32_t& out);

// `value` on the copy `mirror` (the element `eid`) of `family`, then the row's repaint function, then its `shown` step
// when the write changed what the copy held; false when the write or the repaint did not go. `asset` is what an Asset
// look's value names in the copy's lists; other kinds take null.
bool Write(void* mirror, uint32_t eid, const coop::npc_mirror_brain::Family& family,
           const coop::npc_mirror_brain::Look& look, int32_t value, void* asset);

// Whether two values of a look of `kind` tell a guest the same: a timeline's, by running or not; a pitch's,
// within a tenth; another's, by value.
bool Same(coop::npc_mirror_brain::Look::Kind kind, int32_t a, int32_t b);

// The number an Aim look carries for a relative turn, in degrees, and back: two degrees off at most, pitch held inside
// -90..90.
int32_t AimValue(float pitch, float yaw);
void AimTurn(int32_t value, float& pitch, float& yaw);

// The number a Hue look carries for an HSV vector (hue in degrees 0..360, saturation and value 0..1), and back: hue in
// the top 12 bits, then saturation and value in 10 bits each, each rounded to the nearest step and held in its range.
// False when a part is not finite.
bool HueValue(float hue, float saturation, float value, int32_t& out);
void HueParts(int32_t packed, float& hue, float& saturation, float& value);

// A timeline look that waited `waitedMs` for its copy: where the host's has come to, or -1 (at rest, at the end) from
// `lengthMs` on; a resting one stays. A length of 0 is not known and ends nothing.
int32_t AgedPlace(int32_t value, uint64_t waitedMs, int32_t lengthMs);

// The length of the timeline a Timeline look names on `creature`, ms; 0 when it cannot be read.
int32_t LengthMs(void* creature, const coop::npc_mirror_brain::Look& look);

// The kept places go: a class of another world may stand where one of this world did.
void Forget();

}  // namespace coop::creature_look
