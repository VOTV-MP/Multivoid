// ui/overlay_seams.h -- the overlay's side of the engine's present and resize: its listener on the present
// (ue_wrap/engine/present_seam) and its resize brackets, as the host (imgui_overlay.cpp) installs them.
// Both reach the host's frame, bring-up and shutdown through the hooks of ui/overlay_backend.h, never by
// name. Nothing else includes this.

#pragma once

namespace ui::overlay_seams {

// Add the overlay's present listener, have the present functions hooked, and AOB-resolve and MinHook the
// two resize brackets; `armed` receives how many of the `total` seams installed. false = no present seam
// armed, so the overlay cannot draw this run.
bool Install(int& armed, int& total);

// The first call after Install that can judge the draw seams does: when seams were armed and none of them
// has fired, the world is up without a present reaching the overlay, so the draw row of the scan ledger is
// marked missed and one line names each seam resolved / armed / fired. Later calls do nothing. A call with
// the window minimized and nothing fired judges nothing and says so: that window presents nothing. Any thread.
void NoteWorldUp(bool windowMinimized);

}  // namespace ui::overlay_seams
