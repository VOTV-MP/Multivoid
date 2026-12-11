// ui/overlay_texture_probe.h -- the dev probe of overlay_backend::CreateTextureFromBgra, on whichever RHI
// the game presents with (config overlay_texture_probe, env VOTVCOOP_OVERLAY_TEXTURE_PROBE).
//
// One run decides one verdict, from the BACKEND's own texture count (overlay_backend::CountTextures: the
// device object created, the device object freed) and never from a clock. A built frame uploads an 8x8
// BGRA block, checks the count rose by one, checks the refusals (an upload and a release from another
// thread, a short buffer, a side over the cap), draws the block and releases it in that same frame. Each
// later frame reads the count: back to where it began is PASS; still live with nothing releasing is FAIL;
// released but not yet freed waits, up to a frame bound that only says INVALID. The arm `leak` skips the
// release: the red control. A null upload that persists (a swapchain re-arm) is INVALID, not FAIL.
// Then the stale-handle step: the first handle is released a second time, a new texture is uploaded into
// the slot the first one freed, the first handle is released again, and the new texture must stay live.

#pragma once

namespace ui::overlay_texture_probe {

// True while the probe is armed and has no verdict yet, so the overlay builds frames for it even with no
// surface open. Render thread only.
bool WantsFrame();

// Inside a built frame, render thread, after NewFrame: the upload, draw and release frame, then the
// frames that read the count.
void OnFrame();

}  // namespace ui::overlay_texture_probe
