// ui/overlay_seams.cpp -- the overlay's hold on the engine: one listener on the engine's present
// (ue_wrap/engine/present_seam) and its own two resize brackets. Install() adds the listener, has the
// present functions hooked, and AOB-resolves and MinHooks the two per-DX-RHI viewport Resize functions (the
// render-target release bracket). A DX present hands its frame to the host through
// overlay_backend::Overlay().frame; the resize detours bracket the engine's own resize with the backend's
// release and recreate. No DXGI vtable entry is patched, so RivaTuner has nothing of ours to unlink and
// OBS's game capture sees our pixels (docs/ui.md). A Vulkan present does not run a frame itself: the
// listener brings the overlay up on its first call and swaps the loader's present and destroy slots, and
// the frame runs inside the swapped vkQueuePresentKHR (overlay_backend_vk_frame.cpp), the only place that
// has the image index and the semaphore the present waits on.

#include "overlay_seams.h"

#include "ui/overlay_backend.h"
#include "overlay_backend_internal.h"
#include "overlay_backend_vk.h"

#include "ue_wrap/core/hook.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/scan_ledger.h"  // the draw seam and the resize bracket, each found or missed
#include "ue_wrap/core/sig_scan.h"     // FindPattern -- the resize probes
#include "ue_wrap/core/sdk_profile.h"  // the resize signatures and the swapchain offsets
#include "ue_wrap/engine/present_seam.h"
#include "ue_wrap/engine/vulkan_rhi.h" // the Vulkan viewport read and the table it needs

#include <windows.h>
#include <dxgi.h>

#include <atomic>
#include <cstdint>
#include <cstdio>

namespace ui::overlay_seams {
namespace {

namespace present = ue_wrap::present_seam;

std::atomic<bool> g_worldJudged{false};

// Read `viewport + off`, SEH-guarded: a drifted offset must not fault the render thread.
IDXGISwapChain* RawViewportSwapChain(void* viewport, size_t off) {
    if (!viewport) return nullptr;
    __try {
        return *reinterpret_cast<IDXGISwapChain**>(reinterpret_cast<uint8_t*>(viewport) + off);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// The guard covers the QueryInterface, not only the load: QI is a vtable dispatch through the very
// pointer this distrusts. A recook that moves the swapchain field leaves the AOB matching and a
// non-null value at the old offset, so the dispatch is where a drifted offset faults.
bool QiIsSwapChain(IDXGISwapChain* sc) {
    __try {
        IDXGISwapChain* probe = nullptr;
        if (FAILED(sc->QueryInterface(__uuidof(IDXGISwapChain),
                                      reinterpret_cast<void**>(&probe))) || !probe)
            return false;
        probe->Release();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The swapchain, re-read every call and QI-validated on change: a fullscreen transition replaces
// the object, so a cached pointer would draw into an abandoned swapchain; and QueryInterface is a
// COM call on a ~120 Hz path proving an offset, which drifts between builds, not between frames.
// Fails closed: an unprovable pointer yields null, complained about once per pointer.
IDXGISwapChain* ValidatedSwapChain(void* viewport, size_t off, const char* which,
                                   IDXGISwapChain*& lastOk) {
    IDXGISwapChain* sc = RawViewportSwapChain(viewport, off);
    if (!sc) return nullptr;
    if (sc == lastOk) return sc;
    if (!QiIsSwapChain(sc)) {
        static const void* sComplainedAbout = nullptr;
        if (sComplainedAbout != sc) {
            sComplainedAbout = sc;
            UE_LOGE("imgui_overlay: %s -- the pointer at viewport+0x%zX (%p) does not "
                    "QueryInterface as IDXGISwapChain. The offset has drifted for this "
                    "build; the overlay draws NOTHING rather than through an unidentified "
                    "pointer -- re-derive per docs/versioning.md.",
                    which, off, static_cast<void*>(sc));
            ue_wrap::log::Flush();
        }
        return nullptr;
    }
    lastOk = sc;
    return sc;
}

// One proven-pointer cache per RHI, shared by its present and its resize bracket: they read
// the same field of the same viewport.
IDXGISwapChain* g_lastOkSc11 = nullptr;
IDXGISwapChain* g_lastOkSc12 = nullptr;

// The window a swapchain presents to, read off its descriptor. SEH-guarded like the other reads of
// engine-owned pointers; null when the descriptor carries no window.
HWND ReadOutputWindow(IDXGISwapChain* sc) {
    __try {
        DXGI_SWAP_CHAIN_DESC desc{};
        if (FAILED(sc->GetDesc(&desc))) return nullptr;
        return desc.OutputWindow;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// The window is the bring-up's alone: it is read only while the overlay is not yet ready, as the
// bring-up always did, and the target carries none afterwards.
HWND BringUpWindow(IDXGISwapChain* sc) {
    return overlay_backend::Overlay().ready() ? nullptr : ReadOutputWindow(sc);
}

// A DX present: one frame on the swapchain proven under this viewport. The draw is unconditional (a
// wasted draw is harmless).
void DxFrame(overlay_backend::Rhi rhi, void* viewport, size_t scOff, const char* which,
             IDXGISwapChain*& lastOk) {
    if (IDXGISwapChain* sc = ValidatedSwapChain(viewport, scOff, which, lastOk)) {
        if (overlay_backend::SelectRhi(rhi))
            overlay_backend::Overlay().frame({rhi, BringUpWindow(sc), sc, nullptr});
    }
}

// The Vulkan present: the RHI oracle, the bring-up, and the hand-over of the viewport to the swapped
// vkQueuePresentKHR. The engine's Present calls the queue present from inside, on this same thread, so a
// thread-local set around it is how the swapped present learns which viewport it serves. The first call
// brings the overlay up once, in the order verify -> ImGui init -> draw selftest -> ready -> swap the two
// loader slots LAST, so no present reaches a half-built overlay.
bool g_vulkanBringUpTried = false;  // the engine's Present thread is the only writer

void VulkanBringUp(void* viewport, void* presentQueue) {
    if (!ue_wrap::vulkan_rhi::ResolvePixelFormatTable()) return;  // said at Install
    ue_wrap::vulkan_rhi::ViewportState st;
    if (!ue_wrap::vulkan_rhi::ReadViewport(viewport, st)) {
        UE_LOGE("[VK-OVERLAY] bring-up refused: the viewport %p could not be read (a fault or an implausible "
                "value) -- overlay down for this run, presents untouched",
                viewport);
        ue_wrap::log::Flush();
        return;
    }
    // The slots are found here and not at Init: the byte walk costs a scan of the image, which only a
    // Vulkan run should pay.
    if (!overlay_backend::vk::ResolveSlots()) {
        UE_LOGE("[VK-OVERLAY] bring-up refused: a loader slot was not found -- overlay down for this run, "
                "presents untouched");
        ue_wrap::log::Flush();
        return;
    }
    // The bring-up's own queue submits (the draw selftest, the first texture upload) run here, on the RHI
    // thread and before the engine's present body. They are as safe as the per-frame submit: the engine's own
    // submits to this queue run on this thread, and the rare ones from another thread were measured never to
    // overlap a call on the present queue.
    overlay_backend::VulkanFrame vf{viewport, nullptr, presentQueue, 0, nullptr};
    const overlay_backend::FrameTarget target{overlay_backend::Rhi::Vulkan, reinterpret_cast<HWND>(st.hwnd),
                                              nullptr, &vf};
    if (!overlay_backend::Overlay().bringUp(target)) return;
    if (!overlay_backend::vk::SwapSlots()) {
        overlay_backend::Overlay().down();
        ue_wrap::log::Flush();
    }
}

// The overlay's listener on the engine's present, on the thread that presents.
void BeforePresent(const present::Present& p) {
    switch (p.rhi) {
    case present::Rhi::Dx11:
        DxFrame(overlay_backend::Rhi::Dx11, p.viewport, ue_wrap::profile::kD3D11Viewport_SwapChain,
                "FD3D11Viewport::PresentChecked", g_lastOkSc11);
        return;
    case present::Rhi::Dx12:
        DxFrame(overlay_backend::Rhi::Dx12, p.viewport, ue_wrap::profile::kD3D12Viewport_SwapChain,
                "FD3D12Viewport::PresentInternal", g_lastOkSc12);
        return;
    case present::Rhi::Vulkan:
        if (!overlay_backend::SelectRhi(overlay_backend::Rhi::Vulkan)) return;
        if (!g_vulkanBringUpTried) {
            g_vulkanBringUpTried = true;
            VulkanBringUp(p.viewport, p.presentQueue);
        }
        overlay_backend::vk::SetViewport(p.viewport);
        return;
    }
}

void AfterPresent(const present::Present& p) {
    if (p.rhi == present::Rhi::Vulkan) overlay_backend::vk::SetViewport(nullptr);
}

// The resize bracket, on the engine's own seam. IDXGISwapChain::ResizeBuffers fails unless every
// back-buffer reference is released first, and UE turns that failure into a Fatal; our render
// target view is such a reference, and a release bracket on the DXGI function itself is unlinked
// by RivaTuner (measured: the second resize with it armed killed the game). FD3D11Viewport::Resize
// and FD3D12Viewport::ResizeInternal are the engine's private callers, which nothing else patches.
// The swapchain is re-read after the original, never cached: a fullscreen transition can replace
// it. Two signatures: the DX12 seam takes only `this` and reads the extent from a member.
using D3D11ResizeFn = void(__fastcall*)(void* viewport, uint32_t sizeX, uint32_t sizeY,
                                        uint8_t bFullscreen, int32_t pixelFormat);
using D3D12ResizeInternalFn = void(__fastcall*)(void* viewport);
D3D11ResizeFn         g_d3d11ResizeTrampoline = nullptr;
D3D12ResizeInternalFn g_d3d12ResizeTrampoline = nullptr;

// The half both seams share: re-derive the render target after the engine resized. The call to the
// original stays with the caller (the two take different arguments), and `sizeNote` is
// pre-formatted because only one seam has any size to report.
void EngineResizeBracket(const char* which, size_t scOff, overlay_backend::Rhi rhi,
                         IDXGISwapChain*& lastOk,
                         void* viewport, const char* sizeNote) {
    IDXGISwapChain* sc = ValidatedSwapChain(viewport, scOff, which, lastOk);
    if (sc && overlay_backend::Overlay().ready()) {
        overlay_backend::OnResizeRecreate({rhi, nullptr, sc, nullptr});
        // Resizes are rare, so one line each is not spam, and it is the one line that says the
        // bracket ran, with or without RivaTuner in the process.
        UE_LOGI("imgui_overlay: %s%s -- render target rebuilt on %s", which, sizeNote,
                overlay_backend::Kind() ? overlay_backend::Kind() : "?");
        ue_wrap::log::Flush();
    }
    // A null `sc` needs no line: ValidatedSwapChain complained once about the pointer that caused
    // it.
}

void __fastcall D3D11ResizeDetour(void* viewport, uint32_t sizeX, uint32_t sizeY,
                                  uint8_t bFullscreen, int32_t pixelFormat) {
    // The back buffers are about to be recreated.
    overlay_backend::OnResizeRelease(overlay_backend::Rhi::Dx11);
    g_d3d11ResizeTrampoline(viewport, sizeX, sizeY, bFullscreen, pixelFormat);
    char note[96];
    _snprintf_s(note, sizeof(note), _TRUNCATE, " (%ux%u fullscreen=%u fmt=%d)", sizeX, sizeY,
                bFullscreen, pixelFormat);
    EngineResizeBracket("FD3D11Viewport::Resize", ue_wrap::profile::kD3D11Viewport_SwapChain,
                        overlay_backend::Rhi::Dx11, g_lastOkSc11, viewport, note);
}

void __fastcall D3D12ResizeDetour(void* viewport) {
    overlay_backend::OnResizeRelease(overlay_backend::Rhi::Dx12);
    g_d3d12ResizeTrampoline(viewport);
    // No size in the line: ResizeInternal takes only `this`, so four numbers here would be register
    // residue.
    EngineResizeBracket("FD3D12Viewport::ResizeInternal",
                        ue_wrap::profile::kD3D12Viewport_SwapChain, overlay_backend::Rhi::Dx12,
                        g_lastOkSc12, viewport, "");
}

}  // namespace

bool Install(int& armed, int& total) {
    // The listener goes in before the present functions are hooked, so no present finds them without it. A
    // stale resize signature is not fatal: the overlay keeps drawing and says loudly that resizes are
    // unprotected.
    present::AddListener({&BeforePresent, &AfterPresent});
    const int drawArmed = present::Install();
    armed += drawArmed;
    // The overlay's bring-up under Vulkan reads the viewport through this table, and is refused without it.
    if (present::StateOf(static_cast<int>(present::Rhi::Vulkan)).resolved && !ue_wrap::vulkan_rhi::ResolvePixelFormatTable())
        UE_LOGW("imgui_overlay: the GPixelFormats table did not resolve, so the back buffer's format cannot be "
                "read -- the overlay stays down under Vulkan this run.");

    struct Bracket { const char* name; const char* sig; void* detour; void** tramp; };
    const Bracket brackets[] = {
        {"FD3D11Viewport::Resize", ue_wrap::profile::kSigD3D11ViewportResize,
         reinterpret_cast<void*>(&D3D11ResizeDetour),
         reinterpret_cast<void**>(&g_d3d11ResizeTrampoline)},
        {"FD3D12Viewport::ResizeInternal", ue_wrap::profile::kSigD3D12ViewportResizeInternal,
         reinterpret_cast<void*>(&D3D12ResizeDetour),
         reinterpret_cast<void**>(&g_d3d12ResizeTrampoline)},
    };
    total = present::kSeams + static_cast<int>(sizeof(brackets) / sizeof(brackets[0]));
    // The draw row is first decided here by what resolved, and again by what fired at the first world
    // milestone that can judge it (NoteWorldUp); the resize row is decided once the loop has tried both.
    bool drawFound = false, resizeFound = false;
    for (int i = 0; i < present::kSeams; ++i) drawFound = drawFound || present::StateOf(i).resolved;
    for (const Bracket& br : brackets) {
        const uintptr_t at = ue_wrap::FindPattern(br.sig);
        if (!at) {
            UE_LOGW("imgui_overlay: %s signature NOT found -- that seam is ABSENT this "
                    "run.", br.name);
            continue;
        }
        resizeFound = true;
        if (ue_wrap::hook::Install(reinterpret_cast<void*>(at), br.detour, br.tramp)) {
            ++armed;
            UE_LOGI("imgui_overlay: %s resize bracket armed @%p (image+0x%llX)", br.name,
                    reinterpret_cast<void*>(at),
                    static_cast<unsigned long long>(
                        at - reinterpret_cast<uintptr_t>(::GetModuleHandleW(nullptr))));
        } else {
            UE_LOGE("imgui_overlay: %s resolved but MinHook Install FAILED", br.name);
        }
    }
    ue_wrap::scan_ledger::Record(ue_wrap::scan_ledger::Scan::OverlayDraw, drawFound);
    ue_wrap::scan_ledger::Record(ue_wrap::scan_ledger::Scan::OverlayResize, resizeFound);
    // Fail closed on the draw seam only: with none there is no overlay at all, so this returns
    // false. The window messages are routed either way, and the input swallow in
    // HandleWindowMessage sits behind g_imguiReady, so no key is taken for a UI that cannot
    // appear. A missing resize bracket is a degradation, reported above.
    if (drawArmed == 0) {
        UE_LOGE("imgui_overlay: NO DRAW SEAM. None of FD3D11Viewport::PresentChecked, "
                "FD3D12Viewport::PresentInternal and FVulkanViewport::Present resolved, so the overlay "
                "cannot draw and is DISABLED for this run. This is what a game recook looks like from "
                "here -- re-derive the signatures per docs/versioning.md.");
        ue_wrap::log::Flush();
        return false;
    }
    return true;
}

void NoteWorldUp(bool windowMinimized) {
    if (g_worldJudged.load()) return;
    // A minimized window presents nothing, so a silent seam says nothing yet; the latch stays unset.
    if (windowMinimized && !present::AnyFired()) {
        UE_LOGI("imgui_overlay: the window is minimized, so no present is due yet -- the draw seams are not judged "
                "at this world");
        return;
    }
    if (g_worldJudged.exchange(true)) return;
    if (present::AnyFired()) return;
    bool anyArmed = false;
    for (int i = 0; i < present::kSeams; ++i) anyArmed = anyArmed || present::StateOf(i).armed;
    if (!anyArmed) return;  // Install said so already, and the overlay was never set up
    char states[320];
    int at = 0;
    for (int i = 0; i < present::kSeams && at < static_cast<int>(sizeof states); ++i) {
        const present::SeamState s = present::StateOf(i);
        at += std::snprintf(states + at, sizeof states - static_cast<size_t>(at), "%s%s resolved=%s armed=%s fired=no",
                            i ? "; " : "", s.name, s.resolved ? "yes" : "no", s.armed ? "yes" : "no");
    }
    ue_wrap::scan_ledger::Record(ue_wrap::scan_ledger::Scan::OverlayDraw, false);
    UE_LOGE("imgui_overlay: NO DRAW SEAM. The world is up and no present seam has fired, so the overlay "
            "cannot draw this run (%s). The seam of the RHI the game renders with has drifted -- re-derive "
            "the signatures per docs/versioning.md.",
            states);
    ue_wrap::log::Flush();
}

}  // namespace ui::overlay_seams
