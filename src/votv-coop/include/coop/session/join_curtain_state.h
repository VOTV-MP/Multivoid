// coop/session/join_curtain_state.h -- the join's request to cover the screen: one atomic word the join
// writes and the curtain's drawing (ui/join_curtain) reads. The join owns the REQUEST (raise the cover, record
// that it is to lift, drop it); the fade between "lift" and "gone" is the curtain's animation and stays in ui,
// where ImGui's clock lives.
//
// Every writer is one lock-free atomic operation, so any thread may call Show, BeginDismiss and Reset: the
// bringup, net drain, timeline (the harness join loop) and render threads all write it through join_progress,
// and the game thread through event_feed. None touches ImGui (a window that never presented has no context).
// The render thread takes DismissRequested on its next frame and writes Hidden back through FadeDone when its
// fade is over. Lifecycle and measurements: docs/join.md.

#pragma once

namespace coop::join_curtain_state {

enum class Request { Hidden, Shown, DismissRequested };

// Raise the cover -- CLIENT, at its world load (`join_progress::BeginWorldLoad`), and again at the bracket for
// an in-gameplay join that never loads one (alongside `mirror_defer::Arm()`). A plain store, so the second call
// is free. Any thread.
void Show();

// Record that the cover is to lift -- at "primary world assembled" (SnapshotComplete + drain, alongside
// mirror_defer::RevealConfirmedAtLift() so the confirmed world fades IN as the cover fades OUT). Only
// records: the fade starts at the next frame the curtain draws. Idempotent (a second call while already
// requested is ignored, and a call with no cover up does nothing). Any thread.
void BeginDismiss();

// Drop the cover immediately (session teardown / cancel). No fade. Any thread.
void Reset();

// The request as it stands. Any thread.
Request Get();

// How many times a Show or Reset has raised or dropped the cover. The curtain stamps the count a fade began
// under: a fade whose count is not the current one belongs to an earlier cover, so a Show or Reset followed by
// a BeginDismiss between two frames starts a fresh fade instead of finishing the old one. Any thread.
unsigned Generation();

// The curtain's fade is over: Hidden, unless a Show or Reset came since the curtain read the request, which
// stands. Render thread.
void FadeDone();

}  // namespace coop::join_curtain_state
