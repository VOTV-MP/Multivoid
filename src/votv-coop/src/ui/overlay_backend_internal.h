// ui/overlay_backend_internal.h -- TU-private seam between the overlay-backend
// dispatcher (overlay_backend.cpp), the per-RHI implementations
// (overlay_backend_dx11.cpp / overlay_backend_dx12.cpp) and the two callers that build a
// FrameTarget (overlay_seams.cpp, imgui_overlay.cpp). Nothing else may include this (the
// public surface is include/ui/overlay_backend.h). Same pattern as coop/config's
// config_internal.h.

#pragma once

#include <windows.h>

#include <cstdint>
#include <vector>

struct IDXGISwapChain;
struct ImTextureRef;

namespace ui::overlay_backend {

// Which RHI is presenting; set by the engine seam that fired.
enum class Rhi : uint8_t { None, Dx11, Dx12, Vulkan };

// What the Vulkan seam hands one overlay frame; it lives on the stack of whoever fills it.
struct VulkanFrame {
    void*    viewport;
    void*    presentInfo;
    void*    queue;
    uint32_t imageIndex;
    void*    waitOut;
};

// What one overlay frame draws into. The DX seams fill dxgi, and hwnd only until the overlay is up
// (the bring-up is its one reader); Vulkan fills vk.
struct FrameTarget {
    Rhi             rhi;
    HWND            hwnd;
    IDXGISwapChain* dxgi;
    VulkanFrame*    vk;
};

// One table per RHI, every member set except where a half has no meaning for it.
struct BackendOps {
    bool  (*capture)(const FrameTarget&);
    void  (*abandon)();
    bool  (*init)(const FrameTarget&);
    void  (*newFrame)();
    void  (*ensureTarget)(const FrameTarget&);
    void  (*render)(const FrameTarget&);
    void  (*invalidate)();
    void  (*resizeRelease)();
    void  (*resizeRecreate)(const FrameTarget&);
    void* (*textureFromFile)(const wchar_t*, int*, int*);
    void* (*textureFromBgra)(const uint8_t*, unsigned, unsigned);
    void  (*destroyTexture)(void*);
    const char* name;
    // Null: the handle textureFromFile/textureFromBgra returned is the ImTextureID itself.
    ImTextureRef (*textureRef)(void*);
};

namespace detail {

// WIC decode of a PNG/BMP/JPG file to 32bpp BGRA. RHI-agnostic.
bool DecodeImageFileBgra(const wchar_t* path, std::vector<uint8_t>& outBgra,
                         unsigned& outW, unsigned& outH);

}  // namespace detail

}  // namespace ui::overlay_backend

namespace ui::overlay_backend::dx11 {
const BackendOps& Ops();
}  // namespace ui::overlay_backend::dx11

namespace ui::overlay_backend::dx12 {
const BackendOps& Ops();
}  // namespace ui::overlay_backend::dx12

struct ID3D12Device;
struct ID3D12CommandQueue;

namespace ui::overlay_backend::dx12_capture {

ID3D12Device* Device();
ID3D12CommandQueue* TryConfirmQueue(IDXGISwapChain* sc);
void InstallCreationProbe();
void Rearm();

}  // namespace ui::overlay_backend::dx12_capture