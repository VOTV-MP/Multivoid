// ue_wrap/engine/present_seam.h -- the engine's three present functions, one per RHI: FD3D11Viewport::PresentChecked,
// FD3D12Viewport::PresentInternal and FVulkanViewport::Present, each hooked once, and the listeners told of every call.
// Install is called when something reads frames (coop/dev/presented_frame); a game with no such reader has none of them.
// The exe holds all three RHIs, so each resolves and arms then; only the one the game renders with ever fires.

#pragma once

#include <cstdint>

namespace ue_wrap::present_seam {

enum class Rhi : uint8_t { Dx11, Dx12, Vulkan };

// One present. `viewport` is the FD3D11Viewport, FD3D12Viewport or FVulkanViewport being presented; `presentQueue` is
// Vulkan's present queue, null on DirectX.
struct Present {
    Rhi   rhi;
    void* viewport;
    void* presentQueue;
};

// Called on the thread that presents, before and after the engine's own present. Either may be null. Neither may throw,
// and each runs inside the present, so neither may wait in the steady state.
struct Listener {
    void (*before)(const Present&);
    void (*after)(const Present&);
};

// At boot, before Install, on one thread. `before` runs in the order added, `after` in reverse. A fixed table of 4: a
// fifth is refused with an error line.
void AddListener(const Listener& l);

// One present function's state, for a report. `seam` is 0 to kSeams-1, in the order of Rhi.
struct SeamState {
    const char* name;
    bool        resolved, armed, fired;
};
constexpr int kSeams = 3;
SeamState StateOf(int seam);

// Resolves and hooks the three; returns how many armed. Once: a later call hooks nothing and returns the same count.
// ue_wrap::hook::Init comes first.
int Install();

// A present has reached one of the three. Any thread.
bool AnyFired();

}  // namespace ue_wrap::present_seam
