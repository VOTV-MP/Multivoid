// ue_wrap/engine/vulkan_rhi.h -- where the game's Vulkan renderer presents, found in the image.
//
// Engine-wrapper layer (principle 7): no network, gameplay or co-op state. Nothing here installs a hook;
// ue_wrap/engine/present_seam hooks what this finds.
#pragma once

#include <cstdint>

namespace ue_wrap::vulkan_rhi {

// FVulkanViewport::Present's entry, from a stretch of its body (sdk_profile.h); 0 when absent. Searches the
// .text section only and records the outcome as the scan ledger's VulkanPresent row.
std::uintptr_t ResolvePresent();

}  // namespace ue_wrap::vulkan_rhi
