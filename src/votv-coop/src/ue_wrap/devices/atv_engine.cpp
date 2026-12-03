// ue_wrap/devices/atv_engine.cpp -- the engine's sound on a copy no local player drives; see the block on EngineComponent in
// ue_wrap/devices/atv.h. The ATV_C components the game switches only in its own sit, dismount and key events.

#include "ue_wrap/devices/atv.h"

#include "atv_internal.h"  // AtvClass, ReadObj, Field -- shared with atv.cpp

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"  // SetActive, CallParamlessNamed
#include "ue_wrap/core/reflection.h"

#include <cstddef>
#include <initializer_list>

namespace ue_wrap::atv {
namespace {

namespace R = reflection;
using internal::Field;
using internal::ReadObj;

// The engine's sound and smoke components, which the game switches only in its own sit, dismount and key events; indexed by
// EngineComponent. The turbo loop and the volume timeline are driven here but never read.
Field g_engineParts[] = {{L"audio_car_start_Cue"}, {L"audio_car_drive_loop"}, {L"audio_car_drive_start"},
                         {L"audio_car_drive_brake"}, {L"eff_atvExhaust"}, {L"audio_car_stop"}};
Field g_audioTurbo{L"audio_car_turbo"}, g_driveVolumeTL{L"driveVolumeTL"};

void* EnginePart(void* atv, EngineComponent c) {
    return ReadObj(atv, g_engineParts[static_cast<size_t>(c)].Get());
}

bool SetPartActive(void* atv, EngineComponent c, bool on) {
    return component_calls::SetActive(EnginePart(atv, c), on, true);
}

}  // namespace

// The game's sit starts the cue, the loop and the exhaust after its Delay(0), unless isDown() (ATV.cpp:542-558).
bool EngineStart(void* atv, bool withCue, bool& anyOn) {
    anyOn = false;
    bool down = false;
    if (!ReadIsDown(atv, down)) return false;
    if (down) return true;
    bool ok = true;
    for (const EngineComponent c : {EngineComponent::StartCue, EngineComponent::DriveLoop, EngineComponent::Exhaust}) {
        if (c == EngineComponent::StartCue && !withCue) continue;
        const bool on = SetPartActive(atv, c, true);
        anyOn = anyOn || on;
        ok = on && ok;
    }
    return ok;
}

// The stop cue the game's own dismount plays at its end (ATV.cpp:637-643), switched off again.
bool EngineStopCueOff(void* atv) {
    return atv && R::IsLive(atv) && SetPartActive(atv, EngineComponent::Stop, false);
}

// The game's dismount (ATV.cpp:584-644), without its keys, which this copy never wrote.
bool EngineStop(void* atv, bool wasDriving) {
    if (!atv || !R::IsLive(atv)) return false;
    bool ok = SetPartActive(atv, EngineComponent::StartCue, false);
    ok = component_calls::SetActive(ReadObj(atv, g_audioTurbo.Get()), false, true) && ok;
    ok = SetPartActive(atv, EngineComponent::Exhaust, false) && ok;
    ok = SetPartActive(atv, EngineComponent::DriveStart, false) && ok;
    ok = SetPartActive(atv, EngineComponent::DriveLoop, false) && ok;
    ok = SetPartActive(atv, EngineComponent::DriveBrake, false) && ok;
    if (wasDriving) ok = DriveSound(atv, false) && ok;
    bool down = false;
    if (!ReadIsDown(atv, down)) return false;
    return (down || SetPartActive(atv, EngineComponent::Stop, true)) && ok;
}

// The sound branch of the game's sound_drive (ATV.cpp:4188-4215), after the isDrive it writes (4229-4274) and which a copy
// never writes: the drive or the brake sound and the volume
// timeline that eases the loop's volume and pitch (driveVolumeTL, ATV.cpp:3954-3974).
bool DriveSound(void* atv, bool on) {
    bool down = false;
    if (!ReadIsDown(atv, down)) return false;
    if (down) return true;
    bool ok = SetPartActive(atv, EngineComponent::DriveStart, on);
    ok = SetPartActive(atv, EngineComponent::DriveBrake, !on) && ok;
    return component_calls::CallParamlessNamed(ReadObj(atv, g_driveVolumeTL.Get()), on ? L"Play" : L"Reverse") && ok;
}

bool ReadEngineComponentActive(void* atv, EngineComponent c, bool& active) {
    void* const comp = atv && R::IsLive(atv) ? EnginePart(atv, c) : nullptr;
    void* const fn = comp ? R::FindDispatchFunctionCached(R::ClassOf(comp), L"IsActive") : nullptr;
    ParamFrame p(fn);
    if (!fn || !p.valid() || !Call(comp, p)) return false;
    active = p.Get<bool>(L"ReturnValue");
    return true;
}

}  // namespace ue_wrap::atv
