// ui/overlay_seams.h -- the engine seams that deliver each present and each resize, as the host
// (imgui_overlay.cpp) installs them. The seams reach the host's frame, bring-up and shutdown through
// the hooks of ui/overlay_backend.h, never by name. Nothing else includes this.

#pragma once

namespace ui::overlay_seams {

// AOB-resolve and MinHook the present and resize seams; `armed` receives how many of the `total`
// seams installed. false = no draw seam resolved, so the overlay cannot draw this run.
bool Install(int& armed, int& total);

// The first call after Install judges the draw seams: when seams were armed and none of them has fired,
// the world is up without a present reaching the overlay, so the draw row of the scan ledger is marked
// missed and one line names each seam resolved / armed / fired. Later calls do nothing. Any thread.
void NoteWorldUp();

}  // namespace ui::overlay_seams
