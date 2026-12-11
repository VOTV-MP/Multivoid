// ui/overlay_backend_dx12.cpp -- the D3D12 renderer half of ui/overlay_backend.h. The
// presenting-queue capture lives in overlay_backend_dx12_capture.cpp; this TU takes the
// confirmed queue and draws. Frame sync is the vendored example_win32_directx12 shape: a
// per-context fence value, a wait before the allocator reset, a signal after execute. Every
// wait is bounded and checks the device-removed reason on timeout, so a TDR never hangs the
// render thread or shutdown.

#include "ui/overlay_backend.h"

#include "overlay_backend_dx12_internal.h"
#include "overlay_backend_internal.h"
#include "ue_wrap/core/log.h"

#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "imgui.h"
#include "backends/imgui_impl_dx12.h"

namespace ui::overlay_backend::dx12 {

// The state the texture half (overlay_backend_dx12_textures.cpp) shares; declared in
// overlay_backend_dx12_internal.h.
ID3D12CommandQueue* g_queue = nullptr;     // the CONFIRMED presenting queue (AddRef'd)
ID3D12DescriptorHeap* g_srvHeap = nullptr;
ID3D12Fence* g_fence = nullptr;
UINT64 g_lastSignaled = 0;
bool g_live = false;        // InitRenderer committed
bool g_disabled = false;    // device-removed: stop drawing for the rest of the run
ID3D12Device* g_device = nullptr;  // borrowed from dx12_capture (it owns the ref)

namespace {

constexpr UINT kMaxBackBuffers   = 8;
constexpr DWORD kFenceWaitMs     = 2000;  // the bound on every wait

IDXGISwapChain*     g_boundSc = nullptr;   // the swapchain our state belongs to (identity only)
IDXGISwapChain3*    g_sc3 = nullptr;

ID3D12DescriptorHeap* g_rtvHeap = nullptr;
D3D12_CPU_DESCRIPTOR_HANDLE g_rtvHandles[kMaxBackBuffers] = {};
ID3D12Resource* g_backBuffers[kMaxBackBuffers] = {};
UINT g_bufferCount = 0;
DXGI_FORMAT g_rtvFormat = DXGI_FORMAT_UNKNOWN;

struct FrameContext {
    ID3D12CommandAllocator* allocator = nullptr;
    UINT64 fenceValue = 0;
};
FrameContext g_frames[kMaxBackBuffers];
UINT g_frameIndex = 0;

ID3D12GraphicsCommandList* g_list = nullptr;

HANDLE g_fenceEvent = nullptr;

bool g_firstFrameLogged = false;

// ImGui's texture uploads run on their own queue. The game's presenting queue would serialise
// them behind the game's frame work, and ImGui's UpdateTexture ends in an unbounded fence
// wait, the one wait this file cannot bound (the probe below measures it); a separate queue
// keeps the upload off the game's frame. Removing the wait itself needs our own servicing.
ID3D12CommandQueue* g_imguiTexQueue = nullptr;

// One place builds the InitInfo, so InitRenderer and the desc-change re-init agree. The struct
// form of ImGui_ImplDX12_Init is what can describe the atlas with two live textures, and it
// leaves the renderer's has-textures flag set.
bool InitImguiBackend() {
    // Its own queue, for the reasons at g_imguiTexQueue.
    if (!g_imguiTexQueue) {
        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type     = D3D12_COMMAND_LIST_TYPE_DIRECT;
        qd.Flags    = D3D12_COMMAND_QUEUE_FLAG_NONE;
        qd.NodeMask = 1;
        if (FAILED(g_device->CreateCommandQueue(&qd, IID_PPV_ARGS(&g_imguiTexQueue))) ||
            !g_imguiTexQueue) {
            UE_LOGE("imgui_overlay: dx12 could not create the ImGui texture-upload queue");
            return false;
        }
    }
    ImGui_ImplDX12_InitInfo info{};
    info.Device               = g_device;
    info.CommandQueue         = g_imguiTexQueue;
    info.NumFramesInFlight    = static_cast<int>(g_bufferCount);
    info.RTVFormat            = g_rtvFormat;
    info.SrvDescriptorHeap    = g_srvHeap;
    info.SrvDescriptorAllocFn = &SrvAlloc;
    info.SrvDescriptorFreeFn  = &SrvFree;
    if (!ImGui_ImplDX12_Init(&info)) return false;
    // The has-textures flag stays set: the backend services multiple textures, so the atlas grows
    // during play instead of once at boot. One binary must not have two drawable repertoires
    // chosen by the player's GPU API, since the name fold is a build constant: two peers would
    // agree about who collided while disagreeing about what the names look like. The
    // DX12-specific cost is upload, not correctness: every growth goes through UpdateTexture's
    // unbounded fence wait, which the probe below measures, and which is why the atlas ceiling is
    // pinned in ui/fonts.cpp: 2048, and 4096 only under a script face, whose session pays that wait.
    return true;
}

}  // namespace

// The overlay stops submitting for the rest of the run, so nothing will stamp the releases waiting
// for "the next submit": they are keyed to the last submission instead, which is everything that can
// still read them, and ProcessPendingReleases frees them as the fence reaches it.
void DisableOverlay() {
    g_disabled = true;
    StampNextSubmit(g_lastSignaled);
}

void NoteDeviceRemoved(const char* where) {
    if (g_disabled) return;
    DisableOverlay();
    const HRESULT reason = g_device ? g_device->GetDeviceRemovedReason() : E_FAIL;
    UE_LOGE("imgui_overlay: RHI = DX12: GPU wait timed out in %s (removed-reason=0x%08lX) -- "
            "overlay rendering disabled for this run; the game keeps presenting.", where, reason);
    ue_wrap::log::Flush();
}

// A bounded fence wait; false means it timed out and the device-removed path was taken.
bool WaitFence(UINT64 value, const char* where) {
    if (!g_fence || value == 0) return true;
    if (g_fence->GetCompletedValue() >= value) return true;
    if (g_fenceEvent && SUCCEEDED(g_fence->SetEventOnCompletion(value, g_fenceEvent))) {
        if (::WaitForSingleObject(g_fenceEvent, kFenceWaitMs) == WAIT_OBJECT_0) return true;
        NoteDeviceRemoved(where);
        return false;
    }
    // No event, or it could not be armed: spin with the same bound rather than claim success, since
    // a false success resets allocators under live GPU work. About 1 ms granularity; not the
    // steady state.
    for (DWORD waited = 0; waited < kFenceWaitMs; waited += 1) {
        if (g_fence->GetCompletedValue() >= value) return true;
        ::Sleep(1);
    }
    NoteDeviceRemoved(where);
    return false;
}

namespace {

bool WaitGpuIdle(const char* where) { return WaitFence(g_lastSignaled, where); }

void ReleaseSwapchainDerived() {
    for (UINT i = 0; i < kMaxBackBuffers; ++i)
        if (g_backBuffers[i]) { g_backBuffers[i]->Release(); g_backBuffers[i] = nullptr; }
    if (g_rtvHeap) { g_rtvHeap->Release(); g_rtvHeap = nullptr; }
    if (g_sc3) { g_sc3->Release(); g_sc3 = nullptr; }
}

// Re-derive everything that depends on this swapchain's desc: the sc3 interface, the RTV heap
// and per-buffer RTVs, the buffer count and the RTV format. False when the swapchain could not
// be read; the caller leaves the state null and the next present retries.
bool CreateSwapchainDerived(IDXGISwapChain* sc) {
    DXGI_SWAP_CHAIN_DESC desc{};
    if (!g_device || FAILED(sc->GetDesc(&desc))) return false;
    if (FAILED(sc->QueryInterface(IID_PPV_ARGS(&g_sc3))) || !g_sc3) return false;
    if (desc.BufferCount > kMaxBackBuffers)
        UE_LOGW("imgui_overlay: dx12: swapchain has %u buffers (cap %u) -- frames beyond the cap "
                "will not draw", desc.BufferCount, kMaxBackBuffers);
    g_bufferCount = desc.BufferCount > kMaxBackBuffers ? kMaxBackBuffers : desc.BufferCount;
    g_rtvFormat = desc.BufferDesc.Format;

    D3D12_DESCRIPTOR_HEAP_DESC rd{};
    rd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
    rd.NumDescriptors = g_bufferCount;
    rd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
    if (FAILED(g_device->CreateDescriptorHeap(&rd, IID_PPV_ARGS(&g_rtvHeap))) || !g_rtvHeap) {
        ReleaseSwapchainDerived();
        return false;
    }
    const UINT rtvSize = g_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_CPU_DESCRIPTOR_HANDLE h = g_rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < g_bufferCount; ++i) {
        g_rtvHandles[i] = h;
        h.ptr += rtvSize;
        if (SUCCEEDED(sc->GetBuffer(i, IID_PPV_ARGS(&g_backBuffers[i]))) && g_backBuffers[i])
            g_device->CreateRenderTargetView(g_backBuffers[i], nullptr, g_rtvHandles[i]);
    }
    g_boundSc = sc;
    return true;
}

}  // namespace

namespace {

// Free every renderer-owned object, not the capture-owned device and queue. Used by Shutdown
// and by every InitRenderer failure path: on any failure the bring-up releases whatever it
// acquired this call.
void ReleaseRendererState() {
    ReleaseSwapchainDerived();
    for (auto& f : g_frames)
        if (f.allocator) { f.allocator->Release(); f.allocator = nullptr; }
    if (g_list) { g_list->Release(); g_list = nullptr; }
    ReleaseUploadRing();
    if (g_srvHeap) { g_srvHeap->Release(); g_srvHeap = nullptr; }
    if (g_fence) { g_fence->Release(); g_fence = nullptr; }
    if (g_fenceEvent) { ::CloseHandle(g_fenceEvent); g_fenceEvent = nullptr; }
    // Released after ImGui_ImplDX12_Shutdown has run (Shutdown calls it first), so the backend is
    // done submitting on it.
    if (g_imguiTexQueue) { g_imguiTexQueue->Release(); g_imguiTexQueue = nullptr; }
}

// The backend's pipeline state bakes the RTV format and the frames-in-flight count at init, so
// a real change needs a backend re-init; the ImGui context and the Win32 backend survive.
// Shared by the resize bracket and the swapchain-recreation branch.
void ReinitBackendIfDescChanged(UINT oldCount, DXGI_FORMAT oldFormat) {
    if (g_bufferCount == oldCount && g_rtvFormat == oldFormat) return;
    UE_LOGI("imgui_overlay: dx12: swapchain desc changed (buffers %u->%u, format %d->%d) -- "
            "re-initializing the renderer backend", oldCount, g_bufferCount,
            static_cast<int>(oldFormat), static_cast<int>(g_rtvFormat));
    WaitGpuIdle("desc-change");
    ImGui_ImplDX12_Shutdown();
    if (!InitImguiBackend()) {
        UE_LOGE("imgui_overlay: dx12 re-init after a desc change FAILED -- overlay disabled");
        DisableOverlay();
    }
}

// Bring-up step 1. Detects D3D12 off the swapchain (P1/P3 logged once), arms the
// ExecuteCommandLists capture hook, and runs candidate+confirmation on the presenting queue.
// Returns true ONLY when the queue is confirmed -- until then the overlay stays down and Present
// passes through (a handful of frames).
bool CaptureDevice(const FrameTarget& t) {
    IDXGISwapChain* sc = t.dxgi;
    if (g_live) return true;
    ID3D12CommandQueue* confirmed = dx12_capture::TryConfirmQueue(sc);
    g_device = dx12_capture::Device();
    if (!confirmed) return false;
    g_queue = confirmed;
    g_queue->AddRef();
    return true;
}

void AbandonCapture() {
    if (g_queue) { g_queue->Release(); g_queue = nullptr; }
}

bool InitRenderer(const FrameTarget& t) {
    IDXGISwapChain* sc = t.dxgi;
    if (!g_device || !g_queue) return false;
    if (!CreateSwapchainDerived(sc)) {
        UE_LOGE("imgui_overlay: dx12 bring-up failed -- swapchain-derived state (RTVs)");
        ReleaseRendererState();
        return false;
    }
    D3D12_DESCRIPTOR_HEAP_DESC sd{};
    sd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
    sd.NumDescriptors = kTextureSlots + 1;  // slot 0 is the reserve
    sd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
    if (FAILED(g_device->CreateDescriptorHeap(&sd, IID_PPV_ARGS(&g_srvHeap))) || !g_srvHeap) {
        UE_LOGE("imgui_overlay: dx12 bring-up failed -- SRV heap");
        ReleaseRendererState();
        return false;
    }
    // All kMaxBackBuffers allocators, not just the current count: a later swapchain recreation can
    // come back with more buffers, and RenderDrawData indexes the frames by the current count, so
    // a boot-time sizing leaves null slots and a null deref on the render thread. Allocators are
    // cheap.
    for (UINT i = 0; i < kMaxBackBuffers; ++i)
        if (FAILED(g_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                    IID_PPV_ARGS(&g_frames[i].allocator)))) {
            UE_LOGE("imgui_overlay: dx12 bring-up failed -- command allocator %u", i);
            ReleaseRendererState();
            return false;
        }
    if (!CreateUploadRing()) {
        UE_LOGE("imgui_overlay: dx12 bring-up failed -- upload list");
        ReleaseRendererState();
        return false;
    }
    if (FAILED(g_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                           g_frames[0].allocator, nullptr,
                                           IID_PPV_ARGS(&g_list))) ||
        FAILED(g_list->Close())) {
        UE_LOGE("imgui_overlay: dx12 bring-up failed -- command list");
        ReleaseRendererState();
        return false;
    }
    if (FAILED(g_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence)))) {
        UE_LOGE("imgui_overlay: dx12 bring-up failed -- fence");
        ReleaseRendererState();
        return false;
    }
    g_fenceEvent = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_fenceEvent) {
        // Without the event every WaitFence would fake success and reset allocators under live GPU
        // work.
        UE_LOGE("imgui_overlay: dx12 bring-up failed -- fence event");
        ReleaseRendererState();
        return false;
    }
    if (!InitImguiBackend()) {
        UE_LOGE("imgui_overlay: ImGui_ImplDX12_Init failed");
        ReleaseRendererState();
        return false;
    }
    g_live = true;
    UE_LOGI("imgui_overlay: dx12 renderer up -- %u buffers, rtvFormat=%d, queue=%p",
            g_bufferCount, static_cast<int>(g_rtvFormat), static_cast<void*>(g_queue));
    ue_wrap::log::Flush();
    return true;
}

void NewFrame() {
    if (!g_disabled) ImGui_ImplDX12_NewFrame();
}

void InvalidateDeviceObjects() {
    // The font texture may still be referenced by in-flight lists; D3D12 has no driver refcounting
    // to hide that.
    WaitGpuIdle("InvalidateDeviceObjects");
    ImGui_ImplDX12_InvalidateDeviceObjects();
}

void EnsureTarget(const FrameTarget& t) {
    IDXGISwapChain* sc = t.dxgi;
    if (!g_live) return;
    ProcessPendingReleases();  // RenderDrawData may not run for many frames
    if (g_disabled) return;
    if (sc != g_boundSc) {
        // A swapchain recreation never passes through our ResizeBuffers hook. The new chain may be
        // presented by a different queue, and submitting our list on the wrong queue is a
        // cross-queue race on the backbuffer, so: stop drawing, re-arm the capture seeded with the
        // queue we know, and draw again only once it is re-confirmed.
        UE_LOGI("imgui_overlay: dx12: swapchain changed (%p -> %p) -- rebuilding targets and "
                "re-confirming the presenting queue",
                static_cast<void*>(g_boundSc), static_cast<void*>(sc));
        WaitGpuIdle("swapchain-recreate");
        ReleaseSwapchainDerived();
        const UINT oldCount = g_bufferCount;
        const DXGI_FORMAT oldFormat = g_rtvFormat;
        if (!CreateSwapchainDerived(sc)) return;
        ReinitBackendIfDescChanged(oldCount, oldFormat);
        if (g_queue) { g_queue->Release(); g_queue = nullptr; }
        dx12_capture::Rearm();  // seeds the previously confirmed queue as candidate
        return;
    }
    if (!g_rtvHeap) CreateSwapchainDerived(sc);
    if (!g_queue) {  // re-arm in flight: draw again only once re-confirmed
        if (ID3D12CommandQueue* q = dx12_capture::TryConfirmQueue(sc)) {
            g_queue = q;
            g_queue->AddRef();
            UE_LOGI("imgui_overlay: dx12: presenting queue re-confirmed after the swapchain "
                    "change -- drawing resumes");
        }
    }
}

// The upload probe measures a path that already runs: ImGui assigns the draw data's texture
// list unconditionally and the backend services it ungated by the capability flag, so the
// upload path has executed at boot and on every rescale since the ImGui 1.92 upgrade; the
// dynamic atlas changes the frequency, since it grows and repacks during play. Two properties
// make it a permanent probe. The wait is unbounded: UpdateTexture ends in an infinite fence
// wait on the render thread, a DX12-only exposure, since DX11's UpdateSubresource has no fence.
// And the dirty box accumulates: ImGui::Render runs while this function early-outs (the facade
// disabled, a swapchain rebind, a queue re-confirmation), and the first serviced frame pays for
// the whole window, so the probe logs the box, not only the time. It then nulls the list so the
// backend does not repeat the work; DX11 reads the field from its own frame.
void ServiceTexturesTimed(ImDrawData* dd) {
    if (!dd || !dd->Textures) return;
    static double s_lastLog = 0.0;
    static double s_worstMs = 0.0;
    LARGE_INTEGER freq{}, a{}, b{};
    ::QueryPerformanceFrequency(&freq);
    int serviced = 0, boxW = 0, boxH = 0;
    double totalMs = 0.0;
    for (ImTextureData* tex : *dd->Textures) {
        if (!tex || tex->Status == ImTextureStatus_OK) continue;
        const ImTextureRect& r = tex->UpdateRect;
        ::QueryPerformanceCounter(&a);
        ImGui_ImplDX12_UpdateTexture(tex);
        ::QueryPerformanceCounter(&b);
        const double ms = freq.QuadPart
            ? (double(b.QuadPart - a.QuadPart) * 1000.0 / double(freq.QuadPart)) : 0.0;
        totalMs += ms;
        ++serviced;
        if (r.w > boxW) boxW = r.w;
        if (r.h > boxH) boxH = r.h;
    }
    dd->Textures = nullptr;   // serviced above; do not let the backend redo it
    if (serviced == 0) return;
    // The first upload of a run, then only a new worst case, then a heartbeat: enough to price the
    // path without a per-frame line.
    const double now = ImGui::GetTime();
    const bool worse = totalMs > s_worstMs + 0.5;
    if (worse) s_worstMs = totalMs;
    if (worse || s_lastLog == 0.0 || now - s_lastLog > 60.0) {
        s_lastLog = now;
        UE_LOGI("imgui_overlay: dx12 texture upload -- %d texture(s), %.2f ms total, dirty "
                "box up to %dx%d (INFINITE fence wait; worst so far %.2f ms)",
                serviced, totalMs, boxW, boxH, s_worstMs);
    }
}

void RenderDrawData(const FrameTarget& t) {
    IDXGISwapChain* sc = t.dxgi;
    if (!g_live || g_disabled || !g_rtvHeap || !g_sc3 || !g_queue || sc != g_boundSc) return;
    FrameContext& fc = g_frames[g_frameIndex % g_bufferCount];
    ++g_frameIndex;
    if (!fc.allocator) return;  // every slot is created up front
    if (!WaitFence(fc.fenceValue, "frame-context")) return;
    fc.fenceValue = 0;
    if (FAILED(fc.allocator->Reset())) return;
    if (FAILED(g_list->Reset(fc.allocator, nullptr))) return;

    const UINT idx = g_sc3->GetCurrentBackBufferIndex();
    // Past this point the list is recording: every early return must close it, or the next frame
    // resets an allocator whose list is still open.
    if (idx >= g_bufferCount || !g_backBuffers[idx]) { g_list->Close(); return; }

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource = g_backBuffers[idx];
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    g_list->ResourceBarrier(1, &barrier);

    g_list->OMSetRenderTargets(1, &g_rtvHandles[idx], FALSE, nullptr);
    ID3D12DescriptorHeap* heaps[] = {g_srvHeap};
    g_list->SetDescriptorHeaps(1, heaps);
    ImDrawData* dd = ImGui::GetDrawData();
    ServiceTexturesTimed(dd);
    ImGui_ImplDX12_RenderDrawData(dd, g_list);

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    g_list->ResourceBarrier(1, &barrier);
    if (FAILED(g_list->Close())) return;

    ID3D12CommandList* lists[] = {g_list};
    g_queue->ExecuteCommandLists(1, lists);
    const UINT64 value = ++g_lastSignaled;
    if (SUCCEEDED(g_queue->Signal(g_fence, value))) {
        fc.fenceValue = value;
        StampNextSubmit(value);  // textures released while this frame was built die with its GPU work
    }
    ProcessPendingReleases();

    if (!g_firstFrameLogged) {
        g_firstFrameLogged = true;
        UE_LOGI("imgui_overlay: dx12 first frame rendered (%d vertices, %d draw list(s), "
                "backbuffer %u)", dd ? dd->TotalVtxCount : -1, dd ? dd->CmdLists.Size : -1, idx);
        ue_wrap::log::Flush();
    }
}

void OnResizeRelease() {
    if (!g_live) return;
    WaitGpuIdle("resize-release");  // the GPU may still read the buffers we are about to drop
    ReleaseSwapchainDerived();
}

void OnResizeRecreate(const FrameTarget& t) {
    IDXGISwapChain* sc = t.dxgi;
    if (!g_live || g_disabled) return;
    const UINT oldCount = g_bufferCount;
    const DXGI_FORMAT oldFormat = g_rtvFormat;
    if (!CreateSwapchainDerived(sc)) return;
    ReinitBackendIfDescChanged(oldCount, oldFormat);
}

}  // namespace

const BackendOps& Ops() {
    static const BackendOps ops = {
        &CaptureDevice, &AbandonCapture, &InitRenderer, &NewFrame, &EnsureTarget, &RenderDrawData,
        &InvalidateDeviceObjects, &OnResizeRelease, &OnResizeRecreate,
        &CreateTextureFromImageFile, &CreateTextureFromBgra, &DestroyTexture, &Counts, "DX12"};
    return ops;
}

}  // namespace ui::overlay_backend::dx12
