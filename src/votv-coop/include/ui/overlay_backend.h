// ui/overlay_backend.h -- the RHI-specific half of the ImGui overlay.
//
// imgui_overlay.cpp owns the window-message handler and surface compositing (the platform layer);
// this interface owns everything that touches a concrete graphics device: device capture off the
// game's swapchain, the ImGui renderer backend, the render target, and texture creation for UI
// surfaces. One implementation per RHI -- overlay_backend_dx11.cpp, overlay_backend_dx12.cpp and
// overlay_backend_vk.cpp (with overlay_backend_vk_frame.cpp), all shipped -- selected by the engine
// seam that fired (SelectRhi, before each frame), not guessed from the swapchain. No RHI types cross
// this boundary: a FrameTarget carries what one frame draws into.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

struct ImTextureRef;  // imgui.h: what a draw call takes to name a texture

namespace ui::overlay_backend {

enum class Rhi : uint8_t;
struct FrameTarget;  // what one frame draws into; defined for the backends (overlay_backend_internal.h)

// The engine seam that fired names its RHI before it runs the frame; every entry below but the
// resize pair forwards to that RHI's backend. Render thread only. false = the frame is not this
// overlay's: no backend for that RHI, or another RHI already brought the overlay up (the choice is
// latched at the first successful InitRenderer, so a backend that was never initialised cannot run
// a frame; a once-only warning names both).
bool SelectRhi(Rhi rhi);

// The overlay host's four entry points, which the backend and the engine seams under it call. The host
// (ui/imgui_overlay) hands them over once from its Init, before any seam can fire, so nothing in the
// backend names the host and the include circle between them is gone: the dependency points down only.
// `ready`: ImGui and the backend are live (any thread). `frame`: one frame of overlay work, on the thread
// that runs the engine's present. `bringUp`: the bring-up for a target whose own engine seam owns it
// (Vulkan), true once the overlay is ready. `down`: the backend went down after the bring-up, so the
// overlay is not ready any more.
struct OverlayHooks {
    bool (*ready)();
    void (*frame)(const FrameTarget& t);
    bool (*bringUp)(const FrameTarget& t);
    void (*down)();
};

// Once, from the host's Init and before the seams are installed. Not thread-safe against a frame.
void SetOverlayHooks(const OverlayHooks& hooks);

// The hooks the host handed over; every member is set from the first present on.
const OverlayHooks& Overlay();

// The selected RHI's name -- "DX11" / "DX12" / "Vulkan" -- non-null from the first present on (a seam selects
// before the overlay is up, so this does not say bring-up committed), nullptr before. Feeds the RHI
// indicator (F1 menu line + the bring-up log).
const char* Kind();

// First-present bring-up, step 1: capture the device/context off the target (the DX backends:
// the game's swapchain). false = the capture failed or is still pending (DX12 confirms its
// presenting queue over a few frames) -- the overlay stays down and Present passes through.
bool CaptureDevice(const FrameTarget& t);

// Unwind arm for a failure between CaptureDevice and InitRenderer: release
// everything CaptureDevice acquired.
void AbandonCapture();

// Bring-up, step 2 (ImGui context + Win32 backend are live): init the ImGui
// renderer backend and create the render target. false = caller unwinds.
bool InitRenderer(const FrameTarget& t);

// Per-frame, render thread, BEFORE ImGui::NewFrame.
void NewFrame();

// Drop the renderer's device objects so the next NewFrame lazily re-creates
// them (the font-atlas rescale path).
void InvalidateDeviceObjects();

// Re-create the render target if a resize dropped it (cheap no-op otherwise).
void EnsureTarget(const FrameTarget& t);

// Draw ImGui's current draw data into the target's backbuffer.
void RenderDrawData(const FrameTarget& t);

// ResizeBuffers bracket, called only from the DX resize detours: release backbuffer-derived state
// BEFORE the game's resize runs; re-derive it after a successful resize. They take the RHI of the
// seam that fired (the target's `rhi`), not the selected one. A backend without a
// bracket leaves both null.
void OnResizeRelease(Rhi rhi);
void OnResizeRecreate(const FrameTarget& t);

// Decode an image file (PNG/BMP/JPG via WIC) into a device texture. Render thread only. The result is
// an opaque handle for it (an index and a generation), not a draw argument: draw it through
// TextureRef. The caller caches the handle and MUST return it through DestroyTexture when done (a
// dropped handle leaks the texture).
void* CreateTextureFromImageFile(const wchar_t* path, int* outW, int* outH);

// Upload a raw 32bpp BGRA pixel buffer into a device texture. Render thread only: another thread is
// refused (null). `bytes` is the buffer's length: null is also the answer for a null buffer, a side of
// zero or over 4096, and a buffer shorter than w*h*4. The handle is the same kind
// CreateTextureFromImageFile returns: draw it through TextureRef, release it through DestroyTexture.
void* CreateTextureFromBgra(const uint8_t* bgra, size_t bytes, unsigned w, unsigned h);

// The ImGui texture reference to draw a handle from CreateTextureFromImageFile or
// CreateTextureFromBgra with, asked again on every frame it is drawn: a backend that rebuilds its
// device objects (the Vulkan re-init) gives the texture a new device id behind the same handle, and
// the reference follows it. A handle this backend does not hold yields an empty reference. Render
// thread only.
ImTextureRef TextureRef(void* handle);

// Release a texture returned by CreateTextureFromImageFile or CreateTextureFromBgra. Render thread
// only: another thread is refused (like the uploads) and the texture stays live. null is a no-op. A
// handle carries a generation: releasing one that is not live (a second release, or an old copy held
// after its slot went to a new texture) does nothing and says so once, on every RHI.
// The same frame that drew the handle may release it, on every RHI. DX11: the SRV
// is released after the frame's draw (the texture rides its refcount). DX12: the resource and its SRV
// slot are keyed to the fence value the frame being built signals at its submit, and freed when it
// passes; the 256 slots are shared with ImGui's atlas, 8 of which an upload never takes (a full heap
// makes the upload return null). Vulkan: ImGui frees the image, memory, view and descriptor set (the
// samplers are shared) once no frame in flight uses them, and the next NewFrame reaps the slot.
void DestroyTexture(void* handle);

// When the backend rebuilds, a texture the caller holds: DX11 and DX12 keep it across a resize and a
// swapchain change (DX12's desc-change re-init rebuilds ImGui's backend only; our resources, SRV heap
// and fence outlive it). Vulkan's re-init destroys the device image and ImGui re-uploads the retained
// pixels on the next frame behind the same handle, which TextureRef follows. A lost device (DX12's fence
// timeout, a Vulkan failure) ends the overlay for the run: handles stay valid for DestroyTexture, nothing
// draws, and a new upload returns null. So the caller keeps the source pixels and treats a null upload,
// now or later, as "not drawable", never as a state to retry on every frame.

// What the selected backend holds of the textures this interface made, counted where the device object
// really appears and goes (DX11: the SRV is created / released; DX12: the pending entry is freed once its
// fence passes; Vulkan: the slot is reaped after ImGui destroyed the image). `live` is created and not
// yet gone from the device; `releasing` is the part of it the caller released and the backend has not
// freed yet. A texture that is live and not releasing is held by the caller. nullopt off the render
// thread (and before a backend is selected): a refusal is not "nothing live".
struct TextureCounts {
    int live;
    int releasing;
};
std::optional<TextureCounts> CountTextures();

// Dev probe seam: while on, a refused upload or release is counted and returned as null as usual but its
// once-per-process warning is not spent, so a probe that checks the refusals leaves a later genuine one
// loud. Any thread.
void SetQuietRefusals(bool quiet);

// Install the swapchain-creation timing probe (the DX12 stage-1 measurement:
// does our boot precede the game's swapchain creation, and what queue arrives
// as CreateSwapChain*'s pDevice). Called once from imgui_overlay::Init;
// log-only, no behavior change on any RHI. It also adds RestoreEngineSlots to coop::shutdown's list.
void InstallCreationProbe();

// Shutdown: put back the engine's own loader slots the Vulkan backend swapped (a no-op when it swapped
// none). Any thread; in-flight replacements pass through from here on.
void RestoreEngineSlots();


}  // namespace ui::overlay_backend
