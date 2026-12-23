// ue_wrap/engine/present_seam.cpp -- see ue_wrap/engine/present_seam.h.
//
// The present is the engine's, not DXGI's. An inline patch on IDXGISwapChain::Present is the byte region RivaTuner
// restores (a draw hung there died after a frame) and sits below where OBS copies the backbuffer;
// FD3D11Viewport::PresentChecked and FD3D12Viewport::PresentInternal are the engine's own once-per-frame callers of
// that Present, upstream of every external hook, found by AOB (the price every core hook here pays; docs/versioning.md
// covers a recook). Every call reaches the listeners, PresentChecked's non-presenting exits included: they would be a
// site list to mirror.

#include "ue_wrap/engine/present_seam.h"

#include "ue_wrap/core/hook.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"  // the DX present signatures
#include "ue_wrap/core/sig_scan.h"     // FindPattern
#include "ue_wrap/engine/vulkan_rhi.h" // the Vulkan present's resolver

#include <windows.h>

#include <atomic>

namespace ue_wrap::present_seam {
namespace {

struct Seam {
    const char* name;
    bool        resolved;
    bool        armed;
};
Seam g_seams[kSeams] = {{"FD3D11Viewport::PresentChecked", false, false},
                        {"FD3D12Viewport::PresentInternal", false, false},
                        {"FVulkanViewport::Present", false, false}};
std::atomic<bool> g_fired[kSeams];

// Filled at boot before the hooks go in, then only read, on the thread that presents.
constexpr int kMaxListeners = 4;
Listener g_listeners[kMaxListeners]{};
int      g_listenerCount = 0;

void NoteFired(Rhi rhi) {
    std::atomic<bool>& fired = g_fired[static_cast<int>(rhi)];
    if (!fired.load(std::memory_order_relaxed)) fired.store(true, std::memory_order_relaxed);
}

void Before(const Present& p) {
    for (int i = 0; i < g_listenerCount; ++i)
        if (g_listeners[i].before) g_listeners[i].before(p);
}

void After(const Present& p) {
    for (int i = g_listenerCount - 1; i >= 0; --i)
        if (g_listeners[i].after) g_listeners[i].after(p);
}

// The DX return is forwarded as a register-width integer: the DX12 function tail-jumps into Present, whose HRESULT
// return disagrees with UE's bool declaration, and forwarding RAX byte-exact needs no verdict.
using EnginePresentFn = uintptr_t(__fastcall*)(void* viewport, int32_t syncInterval);
EnginePresentFn g_d3d11PresentTrampoline = nullptr;
EnginePresentFn g_d3d12PresentTrampoline = nullptr;

uintptr_t __fastcall D3D11PresentCheckedDetour(void* viewport, int32_t syncInterval) {
    NoteFired(Rhi::Dx11);
    const Present p{Rhi::Dx11, viewport, nullptr};
    Before(p);
    const uintptr_t result = g_d3d11PresentTrampoline(viewport, syncInterval);
    After(p);
    return result;
}

uintptr_t __fastcall D3D12PresentInternalDetour(void* viewport, int32_t syncInterval) {
    NoteFired(Rhi::Dx12);
    const Present p{Rhi::Dx12, viewport, nullptr};
    Before(p);
    const uintptr_t result = g_d3d12PresentTrampoline(viewport, syncInterval);
    After(p);
    return result;
}

// FVulkanViewport::Present. It calls the queue present from inside, on this same thread.
using VulkanPresentFn = bool(__fastcall*)(void* viewport, void* ctx, void* cmd, void* queue,
                                          void* presentQueue, bool lockToVsync);
VulkanPresentFn g_vulkanPresentTrampoline = nullptr;

bool __fastcall VulkanViewportPresentDetour(void* viewport, void* ctx, void* cmd, void* queue,
                                            void* presentQueue, bool lockToVsync) {
    NoteFired(Rhi::Vulkan);
    const Present p{Rhi::Vulkan, viewport, presentQueue};
    Before(p);
    const bool result = g_vulkanPresentTrampoline(viewport, ctx, cmd, queue, presentQueue, lockToVsync);
    After(p);
    return result;
}

}  // namespace

void AddListener(const Listener& l) {
    if (g_listenerCount >= kMaxListeners) {
        UE_LOGE("present_seam: listener refused -- the table holds %d and is full", kMaxListeners);
        return;
    }
    g_listeners[g_listenerCount++] = l;
}

SeamState StateOf(int seam) {
    if (seam < 0 || seam >= kSeams) return {"", false, false, false};
    return {g_seams[seam].name, g_seams[seam].resolved, g_seams[seam].armed,
            g_fired[seam].load(std::memory_order_relaxed)};
}

int Install() {
    static bool sTried = false;
    static int  sArmed = 0;
    if (sTried) return sArmed;
    sTried = true;
    // All three are installed unconditionally: which one the game presents with is unknown at boot. The Vulkan one
    // has no signature string of its own: its resolver is the ue_wrap one.
    struct Target { const char* sig; void* detour; void** tramp; };
    const Target targets[kSeams] = {
        {profile::kSigD3D11ViewportPresentChecked, reinterpret_cast<void*>(&D3D11PresentCheckedDetour),
         reinterpret_cast<void**>(&g_d3d11PresentTrampoline)},
        {profile::kSigD3D12ViewportPresentInternal, reinterpret_cast<void*>(&D3D12PresentInternalDetour),
         reinterpret_cast<void**>(&g_d3d12PresentTrampoline)},
        {nullptr, reinterpret_cast<void*>(&VulkanViewportPresentDetour),
         reinterpret_cast<void**>(&g_vulkanPresentTrampoline)},
    };
    for (int i = 0; i < kSeams; ++i) {
        Seam& seam = g_seams[i];
        const uintptr_t at = targets[i].sig ? FindPattern(targets[i].sig) : vulkan_rhi::ResolvePresent();
        seam.resolved = at != 0;
        if (!at) {
            UE_LOGW("present_seam: %s signature NOT found -- that seam is ABSENT this run.", seam.name);
            continue;
        }
        if (hook::Install(reinterpret_cast<void*>(at), targets[i].detour, targets[i].tramp)) {
            ++sArmed;
            seam.armed = true;
            UE_LOGI("present_seam: %s present seam armed @%p (image+0x%llX)", seam.name, reinterpret_cast<void*>(at),
                    static_cast<unsigned long long>(at - reinterpret_cast<uintptr_t>(::GetModuleHandleW(nullptr))));
        } else {
            UE_LOGE("present_seam: %s resolved but MinHook Install FAILED", seam.name);
        }
    }
    return sArmed;
}

bool AnyFired() {
    for (int i = 0; i < kSeams; ++i)
        if (g_fired[i].load(std::memory_order_relaxed)) return true;
    return false;
}

}  // namespace ue_wrap::present_seam
