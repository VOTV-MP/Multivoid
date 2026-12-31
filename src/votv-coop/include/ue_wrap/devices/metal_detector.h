// ue_wrap/devices/metal_detector.h -- engine access for the metal detector (comp_metalDetector_C), the component on a
// held prop_mdetect_C and on a mainPlayer_C wearing the equipment. Engine-wrapper layer (principle 7): reflected fields,
// the game's own verbs and the game's own effect and sound calls, with no network or coop state. Game thread.
//
// checkRadius runs every 0.25 s while `active`. It traces 500 cm along the detector's forward vector; on a blocking hit it
// sets `hitLoc` and `hitNormal`, and the closest dirthole_item_C within 2500 cm of the hit that lies ahead of it gives
//   powr = (1 - distance / 2500) * dot(forward, bearing) ^ 0.5          (0..1)
//   maxt = lerp(1, 0.05, powr ^ 4)    the seconds between its tick's beeps
//   the beep's pitch lerp(1, 1.5, powr ^ 2), and eff_metalDetectorPulse at the hit with `opacity` lerp(0.1, 1, powr).
// With nothing found `maxt` is 2 and the pitch 0.8; the pulse comes with a found item alone (the check's bytecode, offsets
// 2470-2856 and 3237-3306: each power is the KismetMathLibrary's MultiplyMultiply). The beeping component is the
// detector's own audio component, restarted by each found check and by its tick every `maxt`.

#pragma once

#include "ue_wrap/core/types.h"

namespace ue_wrap {
class CachedObjRef;
}

namespace ue_wrap::metal_detector {

// What one check left in the component, as the game wrote it.
struct Check {
    bool found = false;   // an item in range: the game set `maxt` below 2
    FVector hit{};        // `hitLoc`, the trace's hit: valid when found
    FVector normal{};     // `hitNormal`: valid when found
    float powr = 0.f;     // the strength, 0..1: 0 unless found
};

// A check's results, read right after checkRadius's body ran. False, `out` untouched, when `comp` is not a detector, a field
// does not resolve, or the detector is not `active` (the check returned before it set anything). Offsets are kept per
// class. Game thread.
bool ReadCheck(void* comp, Check& out);

// mainPlayer_C's own `comp_metalDetector`, or null when `player` has none or it is not live. Game thread.
void* PlayerComponent(void* player);

// The game's own activateDetector(on): its `active` flag and its 0.25 s check timer. False when the call does not run. Cold
// (the function is found each call). Game thread.
bool SetActive(void* comp, bool on);

// The check's pulse: eff_metalDetectorPulse spawned at `at`, turned to `normal`, its `opacity` the game's lerp of `powr`.
// False when a step does not run (the asset, the spawn, the component it returns, the parameter's call); each step says so once
// in the log. Game thread.
bool ShowPulse(void* worldContext, const FVector& at, const FVector& normal, float powr);

// Loads the pulse effect and the beep sound now and pins them, so a first check or beep does not load them on the tick and
// no collection takes them after. A path that does not load is said once, as when it is asked for later. Game thread.
void Preload();

// One beep of the detector's sound (detectBeep) from `body`, an actor, at the pitch the game gives that strength. As the game's
// own detector does, it keeps one audio component: `beeper` holds it (empty until the first beep, which spawns it attached to
// the body's root), and each later beep sets its pitch and activates it again, so the sound starts over; a component that sits
// on another actor than `body` is replaced. `falloff` is its attenuation asset: the game gives none, as its listener is the
// holder, and the sound has none of its own, so without one it is heard at full volume across the map. False when the sound
// or a call does not resolve, each said once in the log, and when this player is out of its hearing before the first beep:
// the engine then makes no component. Game thread.
bool PlayBeep(void* body, CachedObjRef& beeper, float powr, bool found, void* falloff);

// An audio component's attenuation asset. Null when the field does not resolve. Game thread.
void* FalloffOf(void* audio);

// The seconds between the detector's own beeps: `maxt`.
float BeepIntervalSeconds(float powr, bool found);

}  // namespace ue_wrap::metal_detector
