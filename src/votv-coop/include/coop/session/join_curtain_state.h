// coop/session/join_curtain_state.h -- the join's request to cover the screen: one atomic word the join
// writes and the cover (ui/join_cover) reads. The join owns the REQUEST (raise the cover, record that it is
// to lift, keep it over the way out, drop it); what is drawn, and the fade between "lift" and "gone", are ui's.
//
// Every writer is one lock-free atomic operation, so any thread may call them: the bringup, net drain and
// timeline (the harness join loop) threads write it through join_progress and the harness, and the game thread
// through event_feed and the cover. Lifecycle and measurements: docs/join.md.

#pragma once

namespace coop::join_curtain_state {

enum class Request {
    Hidden,
    Shown,
    DismissRequested,
    Leaving,   // a join is over and the world it loaded is being left for the menu
};

// Raise the cover -- CLIENT, at its world load (`join_progress::BeginWorldLoad`), and again at the bracket for
// an in-gameplay join that never loads one (alongside `mirror_defer::Arm()`). A plain store, so the second call
// is free. Any thread.
void Show();

// Record that the cover is to lift -- at "primary world assembled" (SnapshotComplete + drain, alongside
// mirror_defer::RevealConfirmedAtLift() so the confirmed world fades IN as the cover fades OUT). Only
// records: the fade is the cover's. Idempotent (a second call while already requested is ignored, and a call
// with no cover up does nothing). Any thread.
void BeginDismiss();

// Drop the cover immediately (session teardown / cancel). No fade. A Leaving request stands: it covers the way
// out, which is still under way. Any thread.
void Reset();

// Keep the cover over the way back to the menu -- CLIENT, before the join's Reset, when a session ends mid-join
// and the world is left for the menu. Nothing is asked at the menu, or while the world reader cannot tell a
// world from the menu. Any thread.
void Leave();

// The way out is over, or will not happen: Leaving becomes Hidden. A call with no Leaving does nothing. Any
// thread.
void EndLeaving();

// The request as it stands. Any thread.
Request Get();

// How many times a Show, Reset or Leave has changed what is asked. The cover stamps the count a fade began
// under: a fade whose count is not the current one belongs to an earlier request, so a Show or Reset followed by
// a BeginDismiss between two frames starts a fresh fade instead of finishing the old one. Any thread.
unsigned Generation();

// The cover's fade is over: Hidden, unless a Show, Reset or Leave came since the cover read the request, which
// stands. Game thread.
void FadeDone();

}  // namespace coop::join_curtain_state
