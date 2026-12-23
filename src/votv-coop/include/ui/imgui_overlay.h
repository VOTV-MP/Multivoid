// ui/imgui_overlay.h -- the Dear ImGui host over the game's swap chain.
//
// The ONE ImGui integration point for the whole mod. It listens on the engine's present
// (ue_wrap/engine/present_seam), hooks its resize, auto-detects the RHI at the swapchain (DX11, DX12 and
// Vulkan draw -- the per-RHI half lives behind ui/overlay_backend.h) and builds an ImGui frame for what asks
// for one. No window of the mod is drawn through it, and it takes no input.
//
// Principle 7: pure engine substrate -- NO gameplay/network logic.
//
// Standalone (RULE 3): OUR vendored ImGui (third_party/imgui), never UE4SS's.

#pragma once

namespace ui::imgui_overlay {

// Install the present/resize hooks + bring up ImGui lazily on the
// first real Present (so the game's device + window already exist). Idempotent;
// safe to call once from harness boot. Returns false if the present-hook target
// couldn't be resolved (logged); the caller may retry. The heavy init (ImGui
// context, backend, RTV) happens inside the Present detour on the
// render thread the first time the game presents a frame.
bool Init();

// Called with every readiness milestone the rig is told (coop/session/rig_ready.h). The first one that
// means a gameplay world is up (hosting, world-ready, solo-world) judges the draw seams: none of the three
// present seams having fired by then is reported once, and the scan ledger's draw row is marked missed. With
// the game's window minimized and nothing fired it judges nothing, and the next such milestone does.
// Any thread.
void OnMilestone(const char* milestone);

// ImGui and the RHI backend are live: the game window has presented a frame and the overlay came up on it,
// so an ImGui context exists. False before that, which for a window minimized or covered from its launch is
// the whole join. Any thread (atomic).
bool ImguiReady();

}  // namespace ui::imgui_overlay
