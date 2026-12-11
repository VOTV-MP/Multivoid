// ui/overlay_backend.cpp -- the RHI dispatcher behind ui/overlay_backend.h.
//
// Owns exactly one concept: WHICH per-RHI implementation is live. The engine seam that fired
// (the D3D11, the D3D12 or the Vulkan present detour) names it through SelectRhi before the frame runs;
// every entry below forwards to that RHI's ops table. DX12 additionally has to capture its
// presenting command queue first (a few frames -- see overlay_backend_dx12_capture.cpp).

#include "ui/overlay_backend.h"

#include "coop/session/shutdown.h"

#include "overlay_backend_internal.h"
#include "overlay_backend_vk.h"
#include "ue_wrap/core/log.h"

#include "imgui.h"

#include <windows.h>
#include <atomic>
#include <wincodec.h>  // WIC: the skins-browser preview decode (PNG/BMP -> BGRA)

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace ui::overlay_backend {
namespace {

OverlayHooks g_hooks{};  // written once by the host's Init, before any seam is armed

const BackendOps* OpsFor(Rhi rhi) {
    switch (rhi) {
        case Rhi::Dx11: return &dx11::Ops();
        case Rhi::Dx12: return &dx12::Ops();
        case Rhi::Vulkan: return &vk::Ops();
        default:        return nullptr;
    }
}

const BackendOps* g_ops = nullptr;  // render-thread-owned (all writers run in the Present detour)
bool g_brought = false;             // an InitRenderer succeeded: the RHI is latched for the run

// The thread that runs the overlay's frames, noted by the bring-up and by every NewFrame (the Present
// detour: the thread that owns the device and the draw lists). A texture upload from any other thread
// would race the backend's device state, so the two upload entries refuse it.
std::atomic<DWORD> g_renderTid{0};

// The probe's refusal checks must not spend the once-per-process warnings (SetQuietRefusals).
std::atomic<bool> g_quietRefusals{false};

bool IsRenderThread() {
    const DWORD tid = g_renderTid.load(std::memory_order_relaxed);
    return tid != 0 && tid == ::GetCurrentThreadId();
}

bool OnRenderThread(const char* what) {
    if (IsRenderThread()) return true;
    const DWORD tid = g_renderTid.load(std::memory_order_relaxed);
    static std::atomic<bool> warned{false};
    if (!g_quietRefusals.load(std::memory_order_relaxed) && !warned.exchange(true))
        UE_LOGW("imgui_overlay: %s refused off the render thread (caller thread %lu, render thread %lu); "
                "further refusals are not logged",
                what, static_cast<unsigned long>(::GetCurrentThreadId()), static_cast<unsigned long>(tid));
    return false;
}

}  // namespace

void SetOverlayHooks(const OverlayHooks& hooks) { g_hooks = hooks; }

const OverlayHooks& Overlay() { return g_hooks; }

bool SelectRhi(Rhi rhi) {
    const BackendOps* want = OpsFor(rhi);
    if (g_brought && want != g_ops) {
        // A backend that was never captured or initialised must not run a frame, so the seam of
        // the other RHI is refused; a second viewport is the only way one could fire.
        static bool warned = false;
        if (!warned) {
            warned = true;
            UE_LOGW("imgui_overlay: the %s present seam fired after the overlay came up on %s -- "
                    "that seam's frames are ignored for the rest of the run",
                    want ? want->name : "unknown-RHI", g_ops->name);
        }
        return false;
    }
    g_ops = want;
    return want != nullptr;
}

const char* Kind() { return g_ops ? g_ops->name : nullptr; }

bool CaptureDevice(const FrameTarget& t) {
    return g_ops && g_ops->capture(t);  // true only once the presenting queue is CONFIRMED
}

void AbandonCapture() {
    if (g_ops) g_ops->abandon();
}

bool InitRenderer(const FrameTarget& t) {
    if (!g_ops || !g_ops->init(t)) return false;
    g_brought = true;
    g_renderTid.store(::GetCurrentThreadId(), std::memory_order_relaxed);
    return true;
}

void NewFrame() {
    g_renderTid.store(::GetCurrentThreadId(), std::memory_order_relaxed);
    if (g_ops) g_ops->newFrame();
}

void InvalidateDeviceObjects() {
    if (g_ops) g_ops->invalidate();
}

void EnsureTarget(const FrameTarget& t) {
    if (g_ops) g_ops->ensureTarget(t);
}

void RenderDrawData(const FrameTarget& t) {
    if (g_ops) g_ops->render(t);
}

// The resize pair is the DX resize bracket's mechanism: a half without one leaves it null. The
// backend is the one of the seam that fired, not the last selected one.
void OnResizeRelease(Rhi rhi) {
    const BackendOps* ops = OpsFor(rhi);
    if (ops && ops->resizeRelease) ops->resizeRelease();
}

void OnResizeRecreate(const FrameTarget& t) {
    const BackendOps* ops = OpsFor(t.rhi);
    if (ops && ops->resizeRecreate) ops->resizeRecreate(t);
}

namespace {

// A backend's own handle becomes the caller's: an index and a generation (overlay_backend_handles.cpp).
// A full table gives the texture back to the backend, so a refused handle never leaves one live.
void* IssueOrDrop(void* native) {
    if (!native) return nullptr;
    if (void* handle = detail::handles::Issue(native)) return handle;
    g_ops->destroyTexture(native);
    UE_LOGW("imgui_overlay: too many live textures -- a texture upload was refused and released");
    return nullptr;
}

}  // namespace

void* CreateTextureFromImageFile(const wchar_t* path, int* outW, int* outH) {
    if (!g_ops || !OnRenderThread("an image-file texture upload")) return nullptr;
    return IssueOrDrop(g_ops->textureFromFile(path, outW, outH));
}

void* CreateTextureFromBgra(const uint8_t* bgra, size_t bytes, unsigned w, unsigned h) {
    if (!g_ops || !OnRenderThread("a BGRA texture upload")) return nullptr;
    return IssueOrDrop(g_ops->textureFromBgra(bgra, bytes, w, h));
}

ImTextureRef TextureRef(void* handle) {
    void* native = detail::handles::Native(handle);
    if (!native || !g_ops) return ImTextureRef();
    if (g_ops->textureRef) return g_ops->textureRef(native);
    return ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(native)));
}

void DestroyTexture(void* handle) {
    // Gated like the uploads: the backends' release queues are plain containers the render thread
    // also walks. A refused release leaves the texture live, which CountTextures shows.
    if (!g_ops || !handle || !OnRenderThread("a texture release")) return;
    void* native = detail::handles::Retire(handle);
    if (native) {
        g_ops->destroyTexture(native);
        return;
    }
    // Not live: released already, or a copy older than the texture that took its slot. Nothing is
    // touched; said once, since the caller's bookkeeping is wrong.
    static std::atomic<bool> warned{false};
    if (!g_quietRefusals.load(std::memory_order_relaxed) && !warned.exchange(true))
        UE_LOGW("imgui_overlay: a texture release named a handle that is not live (released already or stale); "
                "it was ignored, further ones are not logged");
}

std::optional<TextureCounts> CountTextures() {
    if (!g_ops || !IsRenderThread()) return std::nullopt;
    return g_ops->textureCounts();
}

void SetQuietRefusals(bool quiet) { g_quietRefusals.store(quiet, std::memory_order_relaxed); }

void InstallCreationProbe() {
    dx12_capture::InstallCreationProbe();
    // The Vulkan loader slots are put back at shutdown, with the hooks lifted (coop::shutdown). Added here, at
    // boot, and not where the slots are swapped (the first present, on the render thread): an Add there could
    // miss a shutdown, which has no replay. RestoreEngineSlots is a no-op when no slot was swapped.
    coop::shutdown::restoreBeforeHooksGo.Add(&RestoreEngineSlots);
}

void RestoreEngineSlots() { vk::RestoreSlots(); }

// RULE 2: there is deliberately no Shutdown() here, and nothing needs one. InitRenderer's
// failure paths call ReleaseRendererState(); at process exit the OS reclaims what that released;
// and the one thing a dying process actually needs -- stopping new detour entries -- is
// hook::Shutdown's blanket disable.

namespace detail {

bool BgraBlockOk(const uint8_t* bgra, size_t bytes, unsigned w, unsigned h) {
    // 64-bit product: 4096 x 4096 x 4 is 64 MiB, far inside size_t, so the multiply cannot wrap.
    const bool ok = bgra && w >= 1 && h >= 1 && w <= kMaxTextureSide && h <= kMaxTextureSide &&
                    bytes >= static_cast<size_t>(w) * h * 4;
    if (!ok) {
        static std::atomic<bool> warned{false};
        if (!g_quietRefusals.load(std::memory_order_relaxed) && !warned.exchange(true))
            UE_LOGW("imgui_overlay: a BGRA texture upload was refused (buffer %p, %zu bytes, %ux%u; sides 1..%u "
                    "and %zu bytes needed); further refusals are not logged",
                    static_cast<const void*>(bgra), bytes, w, h, kMaxTextureSide,
                    static_cast<size_t>(w) * h * 4);
    }
    return ok;
}

bool DecodeImageFileBgra(const wchar_t* path, std::vector<uint8_t>& outBgra,
                         unsigned& outW, unsigned& outH) {
    if (!path) return false;
    static bool s_comTried = false;
    if (!s_comTried) {
        s_comTried = true;
        // S_FALSE (already init) and RPC_E_CHANGED_MODE (STA already active on
        // this thread) both leave COM usable for CoCreateInstance below.
        ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    }
    IWICImagingFactory* fac = nullptr;
    if (FAILED(::CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&fac))) || !fac)
        return false;
    IWICBitmapDecoder* dec = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    UINT w = 0, h = 0;
    bool ok = false;
    do {
        if (FAILED(fac->CreateDecoderFromFilename(path, nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnDemand, &dec)) || !dec)
            break;
        if (FAILED(dec->GetFrame(0, &frame)) || !frame) break;
        if (FAILED(fac->CreateFormatConverter(&conv)) || !conv) break;
        if (FAILED(conv->Initialize(frame, GUID_WICPixelFormat32bppBGRA,
                                    WICBitmapDitherTypeNone, nullptr, 0.0,
                                    WICBitmapPaletteTypeCustom)))
            break;
        if (FAILED(conv->GetSize(&w, &h)) || !w || !h || w > kMaxTextureSide || h > kMaxTextureSide) break;
        outBgra.assign(static_cast<size_t>(w) * h * 4, 0);
        if (FAILED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(outBgra.size()),
                                    outBgra.data())))
            break;
        ok = true;
    } while (false);
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (dec) dec->Release();
    fac->Release();
    if (ok) { outW = w; outH = h; }
    return ok;
}

}  // namespace detail

}  // namespace ui::overlay_backend
