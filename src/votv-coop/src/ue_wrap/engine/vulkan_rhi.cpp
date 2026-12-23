// ue_wrap/engine/vulkan_rhi.cpp -- see ue_wrap/engine/vulkan_rhi.h.

#include "ue_wrap/engine/vulkan_rhi.h"

#include "ue_wrap/core/scan_ledger.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sig_scan.h"

#include <cstddef>

namespace ue_wrap::vulkan_rhi {

std::uintptr_t ResolvePresent() {
    std::uintptr_t text = 0;
    size_t size = 0;
    std::uintptr_t fn = 0;
    if (MainTextRange(text, size)) {
        const std::uintptr_t hit = FindPatternIn(text, size, profile::kSigVulkanViewportPresentBody);
        if (hit) fn = FunctionStart(hit);
    }
    scan_ledger::Record(scan_ledger::Scan::VulkanPresent, fn != 0);
    return fn;
}

}  // namespace ue_wrap::vulkan_rhi
