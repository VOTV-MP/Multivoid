// ui/overlay_backend_dx12_internal.h -- TU-private seam between the D3D12 renderer (overlay_backend_dx12.cpp:
// the device, the presenting queue, the fence, the frame loop) and its texture half
// (overlay_backend_dx12_textures.cpp: the SRV slot pool, the deferred release queue, the upload ring and the
// texture ops). Nothing else includes this.

#pragma once

#include "overlay_backend_internal.h"

#include <windows.h>
#include <d3d12.h>

#include <cstdint>

struct ImGui_ImplDX12_InitInfo;

namespace ui::overlay_backend::dx12 {

// SRV heap size: index 0 reserved (the no-slot sentinel and the exhausted-pool alias), 1..N allocatable.
constexpr UINT kTextureSlots = 256;

// ---- state defined in overlay_backend_dx12.cpp ----
extern ID3D12Device*         g_device;       // borrowed from dx12_capture (it owns the ref)
extern ID3D12CommandQueue*   g_queue;        // the CONFIRMED presenting queue; null while a re-arm is in flight
extern ID3D12DescriptorHeap* g_srvHeap;
extern ID3D12Fence*          g_fence;
extern UINT64                g_lastSignaled; // the last fence value any submission of ours signalled
extern bool                  g_live;         // InitRenderer committed
extern bool                  g_disabled;     // stop drawing and uploading for the rest of the run

// A bounded fence wait; false means it timed out and the device-removed path was taken.
bool WaitFence(UINT64 value, const char* where);

// ---- defined in overlay_backend_dx12_textures.cpp ----

// The ring of copy contexts the texture uploads use: built at the renderer bring-up, freed with it.
bool CreateUploadRing();
void ReleaseUploadRing();

// Free the releases whose fence has passed; key the releases waiting for "the next submit" to `value`.
void ProcessPendingReleases();
void StampNextSubmit(UINT64 value);

// ImGui's descriptor allocator for its atlas textures, drawing on the same slot pool as ours.
void SrvAlloc(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE* outCpu, D3D12_GPU_DESCRIPTOR_HANDLE* outGpu);
void SrvFree(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE, D3D12_GPU_DESCRIPTOR_HANDLE gpu);

// The texture ops of the ops table.
void* CreateTextureFromBgra(const uint8_t* bgra, size_t bytes, unsigned w, unsigned h);
void* CreateTextureFromImageFile(const wchar_t* path, int* outW, int* outH);
void DestroyTexture(void* id);
TextureCounts Counts();

}  // namespace ui::overlay_backend::dx12
