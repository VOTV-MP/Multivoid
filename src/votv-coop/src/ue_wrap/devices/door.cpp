// ue_wrap/devices/door.cpp -- see ue_wrap/devices/door.h; engine access for the base doors.
// Every field offset is resolved from the live class by name, the timeline's GUID-suffixed ones by
// their prefix, so they stay correct across game builds; a field the door lane needs that does not
// resolve leaves the lane off, said once, since a guessed offset would read whatever a newer build
// keeps there.

#include "ue_wrap/devices/door.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine_component.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <unordered_map>

namespace ue_wrap::door {
namespace {

namespace R = reflection;

// Resolved once at EnsureResolved, then read-only. Published via the resolved flag's release
// store and acquire load, so any thread that sees it set also sees the fully written caches.
// Game-thread writes; observer reads.
std::atomic<bool> g_resolved{false};

int32_t g_keyOff       = -1;       // AtriggerBase_C::Key
int32_t g_isOpenedOff  = -1;       // Adoor_C::isOpened
int32_t g_isMovingOff  = -1;       // Adoor_C::isMoving -- swing in progress
// The swing's direction, 0 opening and 1 closing: doorOpen and doorClose write it in their own body
// before starting the move timeline, and the timeline's finish derives isOpened from it. A hit and
// the jam shake write it too, while the move timeline is still, so the reader takes it only while
// that timeline plays. Read by name; unresolved, the intent reader falls back to the settled flag.
int32_t g_dirOff       = -1;       // Adoor_C::dir
// Adoor_C::jammed: a jammed door's doorOpen plays the jam shake instead of opening. Unresolved, an
// apply leaves a stale local jam where it is.
int32_t g_jammedOff    = -1;
uint8_t g_jammedMask   = 0;
// Adoor_C::ignoreBlackout: the panel's blackout and the press's blackout clause both skip such a door.
int32_t g_ignoreBlackoutOff  = -1;
uint8_t g_ignoreBlackoutMask = 0;
int32_t g_moveOff      = -1;       // Adoor_C::move (UTimelineComponent*), the swing's own timeline
// UTimelineComponent::TheTimeline.bPlaying, the flag IsPlaying returns: its byte in the component
// and its bit (a bitfield it shares with bLooping and bReversePlayback). Offset -1 is unresolved.
int32_t g_playingOff   = -1;
uint8_t g_playingMask  = 0;
// The move timeline's output value and direction, which only the force-snap writes: the timeline's
// finish copies the direction into dir and derives isOpened from it. Their names carry a per-asset
// GUID suffix (move_a_<guid>, move__Direction_<guid>), so they resolve by prefix; unresolved, the
// force-snap moves nothing. The direction is the timeline's own and updates on its next tick, so no
// reader uses it.
int32_t g_moveAlphaOff = -1;       // float, 0 closed .. 1 open
constexpr float kAlphaEps = 1e-3f;  // the timeline's value at an end, as its stop leaves it
int32_t g_moveDirOff   = -1;       // uint8, 0 forward (open), 1 backward (close)
int32_t g_sensorOff    = -1;       // Adoor_C::sensor (UBoxComponent*)
int32_t g_sensorOverlapsOff = -1;  // Adoor_C::sensorOverlaps (TArray<AActor*>)
// The door's power flag, which a press gates on first. A keypad's setActive, ventCrawler (the signal room
// door) and the save write it, and a level trigger's runTrigger 2/3 could; no power path does (the panel's
// blackout leaves it alone, measured).
int32_t g_activeOff      = -1;     // Adoor_C::Active (power): the byte, and its bit among the door's packed bools
uint8_t g_activeMask     = 0;
// Adoor_C::superClosed: a flag the door's own open gate refuses on, read for a dev drill's failure line only.
int32_t g_superClosedOff = -1;
uint8_t g_superClosedMask = 0;

// A door class whose required fields or verbs did not resolve: asked again only when another class
// object comes, said once for it.
void* g_failedCls = nullptr;

// door_C as this world holds it. A Blueprint class can get a new object in a new world, so the pointer is
// kept only while its slot and serial still hold it and is looked up by name again when they do not: one
// slot read a call, and the index lookup only after a world change. Game thread.
ue_wrap::CachedObjRef g_doorClsRef;
void* DoorClass() {
    if (void* c = g_doorClsRef.Get()) return c;
    void* c = ue_wrap::object_index::ClassByName(L"door_C");
    if (c) g_doorClsRef.Set(c);
    return c;
}

// The smart-apply verify list: a door we just tried to animate; if it has not reached the
// target by the deadline (the swing froze, beyond tick range) it is force-snapped. Game
// thread only, bounded (entries clear within a second), drained by the tick.
struct VerifyEntry {
    bool target;
    std::chrono::steady_clock::time_point deadline;
    ue_wrap::CachedObjRef ref;  // the slot-validated door (the map key is compare-only)
};
std::unordered_map<void*, VerifyEntry> g_verify;

// Whether the door's move timeline -- its swing, not the jam shake's -- is playing: the flag its
// own IsPlaying returns, read in place, one byte and no dispatch. False when it cannot say.
bool MoveTimelinePlaying(void* door, bool& playing) {
    if (!door || g_moveOff < 0 || g_playingOff < 0) return false;
    const char* move = *reinterpret_cast<const char* const*>(reinterpret_cast<const char*>(door) + g_moveOff);
    if (!move || !R::IsLive(const_cast<char*>(move))) return false;
    playing = (*reinterpret_cast<const uint8_t*>(move + g_playingOff) & g_playingMask) != 0;
    return true;
}

// One of the door's entry verbs on this instance: its class's own override, resolved per class
// and memoised by the reflection layer.
void* EntryVerb(void* door, const wchar_t* name) {
    if (!door) return nullptr;
    void* cls = R::ClassOf(door);
    return cls ? R::FindDispatchFunctionCached(cls, name) : nullptr;
}

}  // namespace

bool EnsureResolved() {
    if (g_resolved.load(std::memory_order_acquire)) return true;

    // One object-index lookup a call until the class loads, which costs nothing while it has not.
    void* doorCls = DoorClass();
    if (!doorCls || doorCls == g_failedCls) return false;

    // The key is declared on the trigger base, which the property lookup climbs to; the opened flag
    // is declared on the door. The lane needs the four, and runs without the rest.
    const int32_t keyOff = R::FindPropertyOffset(doorCls, L"Key");
    const int32_t isOpenedOff = R::FindPropertyOffset(doorCls, L"isOpened");
    const int32_t isMovingOff = R::FindPropertyOffset(doorCls, L"isMoving");
    int32_t activeOff = -1;
    uint8_t activeMask = 0;
    if (!R::FindBoolProperty(doorCls, L"Active", activeOff, activeMask)) activeOff = -1;
    void* openFn = R::FindFunction(doorCls, L"doorOpen");
    void* closeFn = R::FindFunction(doorCls, L"doorClose");
    if (keyOff < 0 || isOpenedOff < 0 || isMovingOff < 0 || activeOff < 0 || !openFn || !closeFn) {
        g_failedCls = doorCls;
        UE_LOGE("door: door_C did not resolve by name (Key@%d isOpened@%d isMoving@%d Active@%d doorOpen=%p "
                "doorClose=%p) -- the door lane stays off for this class", keyOff, isOpenedOff, isMovingOff,
                activeOff, openFn, closeFn);
        return false;
    }
    const int32_t sensorOff = R::FindPropertyOffset(doorCls, L"sensor");
    const int32_t sensorOverlapsOff = R::FindPropertyOffset(doorCls, L"sensorOverlaps");
    const int32_t dirOff = R::FindPropertyOffset(doorCls, L"dir");
    int32_t jammedOff = -1;
    uint8_t jammedMask = 0;
    if (!R::FindBoolProperty(doorCls, L"jammed", jammedOff, jammedMask)) jammedOff = -1;
    int32_t ignoreBlackoutOff = -1;
    uint8_t ignoreBlackoutMask = 0;
    if (!R::FindBoolProperty(doorCls, L"ignoreBlackout", ignoreBlackoutOff, ignoreBlackoutMask))
        ignoreBlackoutOff = -1;
    int32_t superClosedOff = -1;
    uint8_t superClosedMask = 0;
    if (!R::FindBoolProperty(doorCls, L"superClosed", superClosedOff, superClosedMask)) superClosedOff = -1;
    const int32_t moveOff = R::FindPropertyOffset(doorCls, L"move");
    int32_t playingOff = -1;
    uint8_t playingMask = 0;
    if (void* tlCls = R::FindClass(L"TimelineComponent")) {
        const int32_t tlOff = R::FindPropertyOffset(tlCls, L"TheTimeline");
        void* tlStruct = tlOff >= 0 ? R::PropertyInnerStruct(tlCls, L"TheTimeline") : nullptr;
        int32_t innerOff = -1;
        if (tlStruct && R::FindBoolProperty(tlStruct, L"bPlaying", innerOff, playingMask))
            playingOff = tlOff + innerOff;
    }
    if (playingOff < 0)
        UE_LOGW("door: TimelineComponent.TheTimeline.bPlaying did not resolve -- a swing's intent reads as its "
                "settled state, half a second late");
    if (dirOff < 0 || moveOff < 0)
        UE_LOGW("door: reflected dir or move offset not found (dir=%d move=%d) -- a swing's intent reads as "
                "its settled state, half a second late", dirOff, moveOff);
    const int32_t moveAlphaOff = R::FindPropertyOffsetByPrefix(doorCls, L"move_a_");
    const int32_t moveDirOff = R::FindPropertyOffsetByPrefix(doorCls, L"move__Direction_");
    if (moveAlphaOff < 0 || moveDirOff < 0)
        UE_LOGW("door: the move timeline's value or direction did not resolve (%d, %d) -- a force-snap moves "
                "nothing", moveAlphaOff, moveDirOff);

    // The force-snap's two timeline functions are asked here only so a build without them says so; each
    // call resolves its instance's own, as every verb here does.
    void* moveFinishFn = R::FindFunction(doorCls, L"move__FinishedFunc");
    void* moveUpdateFn = R::FindFunction(doorCls, L"move__UpdateFunc");
    if (!moveFinishFn || !moveUpdateFn)
        UE_LOGW("door: move__FinishedFunc=%p / move__UpdateFunc=%p -- force-snap may not move the mesh",
                moveFinishFn, moveUpdateFn);

    g_keyOff       = keyOff;
    g_isOpenedOff  = isOpenedOff;
    g_isMovingOff  = isMovingOff;
    g_jammedOff    = jammedOff;
    g_jammedMask   = jammedMask;
    g_ignoreBlackoutOff  = ignoreBlackoutOff;
    g_ignoreBlackoutMask = ignoreBlackoutMask;
    g_dirOff       = dirOff;
    g_moveOff      = moveOff;
    g_playingOff   = playingOff;
    g_playingMask  = playingMask;
    g_sensorOff    = sensorOff;
    g_sensorOverlapsOff = sensorOverlapsOff;
    g_moveAlphaOff = moveAlphaOff;
    g_moveDirOff   = moveDirOff;
    g_activeOff      = activeOff;
    g_activeMask     = activeMask;
    g_superClosedOff = superClosedOff;
    g_superClosedMask = superClosedMask;
    g_resolved.store(true, std::memory_order_release);
    UE_LOGI("door: resolved door_C=%p Key@0x%04X isOpened@0x%04X dir@0x%04X move@0x%04X "
            "sensorOverlaps@0x%04X Active@0x%04X doorOpen=%p doorClose=%p", doorCls, keyOff,
            isOpenedOff, dirOff < 0 ? 0xFFFF : dirOff, moveOff < 0 ? 0xFFFF : moveOff,
            sensorOverlapsOff < 0 ? 0xFFFF : sensorOverlapsOff, activeOff, openFn, closeFn);
    return true;
}

int ReadSensorOverlaps(void* door, void** out, int maxOut) {
    if (!door || g_sensorOverlapsOff < 0) return -1;
    // TArray<AActor*>: the element pointer, then the count and the capacity.
    const std::uint8_t* base = reinterpret_cast<const std::uint8_t*>(door) + g_sensorOverlapsOff;
    void* const* data = *reinterpret_cast<void* const* const*>(base);
    const std::int32_t num = *reinterpret_cast<const std::int32_t*>(base + sizeof(void*));
    const std::int32_t max = *reinterpret_cast<const std::int32_t*>(base + sizeof(void*) + 4);
    if (num < 0 || num > max || (num > 0 && !data)) return -1;  // not an array this build can read
    for (int i = 0; i < num && i < maxOut; ++i) out[i] = data[i];
    return num;
}

bool ReadSensorBox(void* door, FVector& centre, FVector& halfExtent) {
    if (!door || g_sensorOff < 0) return false;
    void* sensor = *reinterpret_cast<void* const*>(reinterpret_cast<const char*>(door) + g_sensorOff);
    if (!sensor || !R::IsLive(sensor)) return false;
    void* cls = R::ClassOf(sensor);
    void* fn = cls ? R::FindDispatchFunctionCached(cls, L"GetScaledBoxExtent") : nullptr;
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid() || !Call(sensor, f)) return false;
    halfExtent = f.Get<FVector>(L"ReturnValue");
    centre = ue_wrap::engine::GetComponentLocation(sensor);
    return true;
}

bool IsDoor(void* obj) {
    if (!obj || !g_resolved.load(std::memory_order_acquire)) return false;
    void* doorCls = DoorClass();
    void* cls = R::ClassOf(obj);
    return doorCls && cls && R::IsDescendantOfAny(cls, &doorCls, 1);
}

std::wstring GetKeyString(void* door) {
    if (!door || g_keyOff < 0) return std::wstring();
    const R::FName& key = *reinterpret_cast<const R::FName*>(
        reinterpret_cast<const char*>(door) + g_keyOff);
    return R::ToString(key);
}

bool TryReadOpen(void* door, bool& open) {
    if (!door || g_isOpenedOff < 0) return false;
    open = *reinterpret_cast<const bool*>(
        reinterpret_cast<const char*>(door) + g_isOpenedOff);
    return true;
}

bool TryReadMoving(void* door, bool& moving) {
    if (!door || g_isMovingOff < 0) return false;
    moving = *reinterpret_cast<const bool*>(reinterpret_cast<const char*>(door) + g_isMovingOff);
    return true;
}

bool TryReadOpenIntent(void* door, bool& open) {
    if (!door || g_isOpenedOff < 0) return false;
    const char* base = reinterpret_cast<const char*>(door);
    const bool isOpened = *reinterpret_cast<const bool*>(base + g_isOpenedOff);
    // While the door's move timeline plays, report the swing's destination instead of the opened
    // flag (set at the swing's end, half a second later), so the host sends an open or close the
    // instant it begins: the door's own dir, which doorOpen and doorClose write in their own body
    // before starting that timeline, so a read straight after the verb sees it. The same once the
    // timeline has stopped at that end but the swing's end function has not yet rewritten the flag:
    // the finish window, which a read between verbs can land in. Any other motion -- the jam shake
    // sets isMoving and plays its own timeline -- leaves the door where its opened flag says. The
    // timeline's flag is read only while isMoving is set: a byte read, and none at rest.
    const bool moving = (g_isMovingOff >= 0) &&
        *reinterpret_cast<const bool*>(base + g_isMovingOff);
    bool swinging = false, inWindow = false, toOpen = false;
    if (moving && g_dirOff >= 0 && MoveTimelinePlaying(door, swinging) && swinging)
        open = *reinterpret_cast<const uint8_t*>(base + g_dirOff) == 0;
    else if (moving && TryReadFinishWindow(door, inWindow, toOpen) && inWindow)
        open = toOpen;
    else
        open = isOpened;
    return true;
}

bool CallPress(void* door, void* player, uint8_t action) {
    void* fn = EntryVerb(door, L"actionOptionIndex");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<void*>(L"player", player);
    f.Set<uint8_t>(L"action", action);
    return Call(door, f);
}

bool CallHit(void* door, void* instigator, float damage) {
    void* fn = EntryVerb(door, L"addDamage");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<void*>(L"actor", instigator);
    f.Set<float>(L"damage", damage);
    return Call(door, f);
}

bool CallCrowbarOpen(void* door) {
    void* fn = EntryVerb(door, L"crowbarOpen");
    if (!fn) return false;  // not a pryable door
    ParamFrame f(fn);
    if (!f.valid()) return false;
    return Call(door, f);  // no crowbar: the pry is the same hit of 100 either way
}

bool CallDoorOpen(void* door, bool bypass) {
    void* fn = EntryVerb(door, L"doorOpen");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<bool>(L"bypassCheck", bypass);
    return Call(door, f);
}

bool CallDoorClose(void* door, bool bypass) {
    void* fn = EntryVerb(door, L"doorClose");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<bool>(L"bypassCheck", bypass);
    return Call(door, f);
}

bool TryReadActive(void* door, bool& on) {
    if (!door || !g_resolved.load(std::memory_order_acquire) || g_activeOff < 0) return false;
    on = (*(reinterpret_cast<const uint8_t*>(door) + g_activeOff) & g_activeMask) != 0;
    return true;
}

bool WriteActive(void* door, bool on) {
    if (!door || !g_resolved.load(std::memory_order_acquire) || g_activeOff < 0) return false;
    uint8_t& byte = *(reinterpret_cast<uint8_t*>(door) + g_activeOff);
    byte = on ? static_cast<uint8_t>(byte | g_activeMask) : static_cast<uint8_t>(byte & ~g_activeMask);
    return true;
}

bool TryReadIgnoresBlackout(void* door, bool& ignores) {
    if (!door || !g_resolved.load(std::memory_order_acquire) || g_ignoreBlackoutOff < 0) return false;
    ignores = (*(reinterpret_cast<const uint8_t*>(door) + g_ignoreBlackoutOff) & g_ignoreBlackoutMask) != 0;
    return true;
}

bool TryReadSuperClosed(void* door, bool& closed) {
    if (!door || !g_resolved.load(std::memory_order_acquire) || g_superClosedOff < 0) return false;
    closed = (*(reinterpret_cast<const uint8_t*>(door) + g_superClosedOff) & g_superClosedMask) != 0;
    return true;
}

bool TryReadFinishWindow(void* door, bool& inWindow, bool& toOpen) {
    if (!door || g_isMovingOff < 0 || g_dirOff < 0 || g_moveAlphaOff < 0) return false;
    const char* base = reinterpret_cast<const char*>(door);
    bool playing = false;
    if (!MoveTimelinePlaying(door, playing)) return false;
    const bool moving = *reinterpret_cast<const bool*>(base + g_isMovingOff);
    toOpen = *reinterpret_cast<const uint8_t*>(base + g_dirOff) == 0;
    // The timeline's value is 0 closed and 1 open; a stop at either end reads it exactly there.
    const float alpha = *reinterpret_cast<const float*>(base + g_moveAlphaOff);
    inWindow = moving && !playing && (toOpen ? alpha >= 1.f - kAlphaEps : alpha <= kAlphaEps);
    return true;
}

void DescribeSwing(void* door, char* out, size_t n) {
    if (!out || n == 0) return;
    out[0] = 0;
    if (!door || !g_resolved.load(std::memory_order_acquire)) return;
    const char* base = reinterpret_cast<const char*>(door);
    auto flag = [base](int32_t off) { return off < 0 ? -1 : (*reinterpret_cast<const bool*>(base + off) ? 1 : 0); };
    bool playing = false;
    const int play = MoveTimelinePlaying(door, playing) ? (playing ? 1 : 0) : -1;
    const int dir = g_dirOff < 0 ? -1 : *reinterpret_cast<const uint8_t*>(base + g_dirOff);
    const int jammed = g_jammedOff < 0 ? -1 : ((*reinterpret_cast<const uint8_t*>(base + g_jammedOff) & g_jammedMask) ? 1 : 0);
    const float alpha = g_moveAlphaOff < 0 ? -1.f : *reinterpret_cast<const float*>(base + g_moveAlphaOff);
    std::snprintf(out, n, "isOpened=%d isMoving=%d dir=%d playing=%d jammed=%d alpha=%.2f", flag(g_isOpenedOff),
                  flag(g_isMovingOff), dir, play, jammed, alpha);
}

// Snap a door fully to a state, mesh and flag, proximity-independent: set the timeline alpha
// to the end and the direction, call the update function (which lerps the mesh from the
// alpha, the visual snap; the finished function only sets the flag and stops the timeline,
// never moving the mesh), then the finished function for the state.
static void ForceTo(void* door, bool open) {
    // Idempotent: if the opened flag already matches, do nothing. The finished function re-fires
    // the open or close sound and the opened delegate, so a second force on an already-open door
    // double-sounds; two callers can reach the same open door in adjacent ticks (the keypad
    // accept's force open and the door's own native chain from the replayed digit), and this
    // guard makes both safe.
    if (g_isOpenedOff >= 0 &&
        *reinterpret_cast<const bool*>(reinterpret_cast<const char*>(door) + g_isOpenedOff) == open)
        return;
    if (g_moveAlphaOff < 0 || g_moveDirOff < 0) return;
    *reinterpret_cast<float*>(reinterpret_cast<char*>(door) + g_moveAlphaOff) = open ? 1.0f : 0.0f;
    *reinterpret_cast<uint8_t*>(reinterpret_cast<char*>(door) + g_moveDirOff)  = open ? 0 : 1;  // Forward/Backward
    if (void* fn = EntryVerb(door, L"move__UpdateFunc")) { ParamFrame u(fn); if (u.valid()) Call(door, u); }  // the MESH
    if (void* fn = EntryVerb(door, L"move__FinishedFunc")) { ParamFrame f(fn); if (f.valid()) Call(door, f); }  // isOpened
}

void ForceOpen(void* door)  { if (door) ForceTo(door, true); }
void ForceClose(void* door) { if (door) ForceTo(door, false); }

void StopSwing(void* door) {
    if (!door || g_moveOff < 0) return;
    void* const move = *reinterpret_cast<void* const*>(reinterpret_cast<const char*>(door) + g_moveOff);
    if (!move || !R::IsLive(move)) return;
    if (void* fn = R::FindDispatchFunctionCached(R::ClassOf(move), L"Stop")) {
        ParamFrame f(fn);
        if (f.valid()) Call(move, f);
    }
}

void SmartApply(void* door, bool open) {
    if (!door) return;
    // If the door is already swinging toward this target, do nothing: re-triggering the swing, or
    // registering a verify that later force-snaps it, plays its sound a second time. Let the swing
    // finish.
    const bool moving = g_isMovingOff >= 0 &&
        *reinterpret_cast<const bool*>(reinterpret_cast<const char*>(door) + g_isMovingOff);
    bool heading = false;
    if (moving && TryReadOpenIntent(door, heading) && heading == open) return;
    // Idempotent: a settled door already at the target is left alone. Re-running the blueprint
    // chain on a matching door is destructive, not just wasteful: the open swing is additive
    // (the target is the current pose plus a delta), so re-opening an already-open door drives
    // it past its frame into the wall, the join-time clipping every connect snapshot once
    // produced on saved-open doors. The mid-swing case stays non-idempotent on purpose: the
    // opened flag lags the animation, so a match while moving the wrong way means the authority
    // wants the swing reversed; fall through and re-command it.
    if (!moving && g_isOpenedOff >= 0 &&
        *reinterpret_cast<const bool*>(reinterpret_cast<const char*>(door) + g_isOpenedOff) == open)
        return;
    // A door the authority opened is not jammed there, so a jam this copy still holds is stale: a
    // joiner loads `jammed` from the save and runs its own unjam timer from its own load, and a
    // jammed copy's doorOpen would play the jam shake instead of opening.
    if (open && g_jammedOff >= 0) {
        uint8_t& jammed = *reinterpret_cast<uint8_t*>(reinterpret_cast<char*>(door) + g_jammedOff);
        jammed = static_cast<uint8_t>(jammed & ~g_jammedMask);
    }
    // Play the native animated swing (smooth wherever the door ticks, no magic radius).
    if (open) CallDoorOpen(door, true); else CallDoorClose(door, true);
    // A copy that does not tick freezes mid-swing. Verify shortly: a ticking door reaches the
    // target before the deadline (removed, no snap); a frozen one is force-snapped so its state
    // stays correct. The deadline exceeds the longest swing, so a slow but completing animation
    // is never double-finished.
    VerifyEntry ve{ open, std::chrono::steady_clock::now() + std::chrono::milliseconds(1500), {} };
    ve.ref.Set(door);  // fresh at the apply seam
    g_verify[door] = ve;
}

void TickSmartApply() {
    if (g_verify.empty()) return;
    const auto now = std::chrono::steady_clock::now();
    for (auto it = g_verify.begin(); it != g_verify.end();) {
        void* door = it->second.ref.Get();  // slot-validated (the key is compare-only)
        if (!door || g_isOpenedOff < 0) { it = g_verify.erase(it); continue; }
        const bool cur = *reinterpret_cast<bool*>(reinterpret_cast<char*>(door) + g_isOpenedOff);
        if (cur == it->second.target) { it = g_verify.erase(it); continue; }  // animation completed -> smooth, no snap
        if (now >= it->second.deadline) {                                     // froze (far) -> guarantee the state
            if (it->second.target) ForceOpen(door); else ForceClose(door);
            it = g_verify.erase(it);
        } else {
            ++it;
        }
    }
}

void* PartOf(void* door, const wchar_t* name) {
    if (!door || !name) return nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(door), name);
    if (off < 0) return nullptr;
    void* part = *reinterpret_cast<void* const*>(reinterpret_cast<const char*>(door) + off);
    return (part && R::IsLive(part)) ? part : nullptr;
}

bool CallRunTrigger(void* door, void* owner, int32_t index) {
    void* fn = EntryVerb(door, L"runTrigger");
    if (!fn) return false;
    ParamFrame f(fn);
    if (!f.valid() || !f.Set<void*>(L"owner", owner) || !f.Set<int32_t>(L"index", index)) return false;
    return Call(door, f);
}

}  // namespace ue_wrap::door
