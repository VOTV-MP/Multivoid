// ue_wrap/engine/engine_timeline.h -- a UTimelineComponent: whether it runs, which way, and where, read in place, and
// the verbs that start, move and stop it. Engine-wrapper layer (principle 7): no gameplay, network or coop state.
// Game thread.
// Implementation: src/ue_wrap/engine/engine_timeline.cpp.

#pragma once

namespace ue_wrap::engine_timeline {

// UTimelineComponent::TheTimeline's run, direction and place, as the component itself keeps them: Play and
// Reverse write them at once, where a device's own copy of the direction waits for the timeline's next tick.
struct State {
    bool  playing = false;
    bool  reverse = false;
    float position = 0.0f;
};

// Read the timeline in place: one struct read and no dispatch. False when `timeline` is null or dead, or the
// timeline's layout did not resolve (said once, and the reader stays off, since a missing member will not appear
// later).
bool Read(void* timeline, State& out);

// UTimelineComponent::Play and Reverse: from where it stands, forwards or back.
bool Play(void* timeline);
bool Reverse(void* timeline);

// UTimelineComponent::PlayFromStart and ReverseFromEnd, as a device's graph calls them.
bool PlayFromStart(void* timeline);
bool ReverseFromEnd(void* timeline);

// UTimelineComponent::SetPlaybackPosition: it stands at `seconds`. With `events` the events on the way fire; with
// `update` its update runs in this very call and moves what the timeline moves.
bool SetPlaybackPosition(void* timeline, float seconds, bool events, bool update);

// UTimelineComponent::Stop: it stays where it is.
bool Stop(void* timeline);

// UTimelineComponent::GetTimelineLength, in seconds; false when the call did not run.
bool Length(void* timeline, float& seconds);

}  // namespace ue_wrap::engine_timeline
