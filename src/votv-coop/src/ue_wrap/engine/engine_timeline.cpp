// ue_wrap/engine/engine_timeline.cpp -- see ue_wrap/engine/engine_timeline.h.

#include "ue_wrap/engine/engine_timeline.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>

namespace ue_wrap::engine_timeline {
namespace {

namespace R = reflection;

struct Bool { int32_t off = -1; uint8_t mask = 0; };

Bool    g_reverse, g_playing;
int32_t g_position = -1;
bool    g_resolved = false;
bool    g_latchedOff = false;

const uint8_t* Base(const void* obj) { return reinterpret_cast<const uint8_t*>(obj); }

bool Bit(const void* obj, const Bool& b) { return (Base(obj)[b.off] & b.mask) != 0; }

// Resolve once, from the engine's class: the layout is the engine's, the same for every timeline.
bool EnsureResolved() {
    if (g_resolved) return true;
    if (g_latchedOff) return false;
    void* cls = object_index::ClassByName(L"TimelineComponent");
    if (!cls) return false;  // not loaded yet: asked again, one hash lookup and no walk of the object array
    const int32_t tl = R::FindPropertyOffset(cls, L"TheTimeline");
    void* st = tl >= 0 ? R::PropertyInnerStruct(cls, L"TheTimeline") : nullptr;
    Bool rev, play;
    const int32_t pos = st ? R::FindPropertyOffset(st, L"Position") : -1;
    if (st && R::FindBoolProperty(st, L"bReversePlayback", rev.off, rev.mask) &&
        R::FindBoolProperty(st, L"bPlaying", play.off, play.mask) && rev.mask && play.mask && pos >= 0) {
        g_reverse = {tl + rev.off, rev.mask};
        g_playing = {tl + play.off, play.mask};
        g_position = tl + pos;
        g_resolved = true;
        return true;
    }
    g_latchedOff = true;
    UE_LOGW("engine_timeline: TimelineComponent.TheTimeline did not resolve (bPlaying, bReversePlayback or Position) "
            "-- timeline reads stay off; game version mismatch?");
    return false;
}

// A function of the engine's timeline class, found once it is loaded.
void* TimelineFn(void*& slot, const wchar_t* name) {
    if (!slot)
        if (void* const cls = object_index::ClassByName(L"TimelineComponent")) slot = R::FindFunction(cls, name);
    return slot;
}

}  // namespace

bool Read(void* timeline, State& out) {
    if (!timeline || !R::IsLive(timeline) || !EnsureResolved()) return false;
    out.playing = Bit(timeline, g_playing);
    out.reverse = Bit(timeline, g_reverse);
    out.position = *reinterpret_cast<const float*>(Base(timeline) + g_position);
    return true;
}

bool Play(void* timeline) {
    return timeline && R::IsLive(timeline) && component_calls::CallParamlessNamed(timeline, L"Play");
}

bool Reverse(void* timeline) {
    return timeline && R::IsLive(timeline) && component_calls::CallParamlessNamed(timeline, L"Reverse");
}

bool PlayFromStart(void* timeline) {
    return timeline && R::IsLive(timeline) && component_calls::CallParamlessNamed(timeline, L"PlayFromStart");
}

bool ReverseFromEnd(void* timeline) {
    return timeline && R::IsLive(timeline) && component_calls::CallParamlessNamed(timeline, L"ReverseFromEnd");
}

bool SetPlaybackPosition(void* timeline, float seconds, bool events, bool update) {
    static void* s_fn = nullptr;
    if (!timeline || !R::IsLive(timeline) || !TimelineFn(s_fn, L"SetPlaybackPosition")) return false;
    ParamFrame frame(s_fn);
    frame.Set<float>(L"NewPosition", seconds);
    frame.Set<bool>(L"bFireEvents", events);
    frame.Set<bool>(L"bFireUpdate", update);
    return Call(timeline, frame);
}

bool Stop(void* timeline) {
    return timeline && R::IsLive(timeline) && component_calls::CallParamlessNamed(timeline, L"Stop");
}

bool Length(void* timeline, float& seconds) {
    static void* s_fn = nullptr;
    if (!timeline || !R::IsLive(timeline) || !TimelineFn(s_fn, L"GetTimelineLength")) return false;
    ParamFrame frame(s_fn);
    if (!Call(timeline, frame)) return false;
    seconds = frame.Get<float>(L"ReturnValue");
    return true;
}

}  // namespace ue_wrap::engine_timeline
