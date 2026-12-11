// ui/overlay_backend_dx12_textures.cpp -- the texture half of the D3D12 renderer: the SRV slot pool shared
// with ImGui's atlas, the fence-deferred release queue, the ring of copy contexts and the three texture
// ops of ui/overlay_backend.h (upload from pixels, upload from a file, release). The device, the presenting
// queue, the fence and the frame loop live in overlay_backend_dx12.cpp, which this file reads through
// overlay_backend_dx12_internal.h.

#include "ui/overlay_backend.h"

#include "overlay_backend_dx12_internal.h"
#include "overlay_backend_internal.h"
#include "ue_wrap/core/log.h"

#include <windows.h>
#include <d3d12.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "imgui.h"
#include "backends/imgui_impl_dx12.h"

namespace ui::overlay_backend::dx12 {

constexpr UINT kAtlasReserved    = 8;     // free slots our uploads leave to ImGui's atlas (see AllocSlot)

// Texture uploads: a ring of copy contexts, each with its own allocator, list and the fence value of its
// last copy. An upload takes the next context and waits only for THAT context's previous copy, which
// is complete unless the ring wrapped inside one frame; N uploads in a frame wait for nothing until
// the N+1-th would reuse the first.
constexpr UINT kUploadRing = 8;
struct UploadCtx {
    ID3D12CommandAllocator*    alloc = nullptr;
    ID3D12GraphicsCommandList* list  = nullptr;
    UINT64 fence = 0;
};
UploadCtx g_upload[kUploadRing];
UINT g_uploadNext = 0;

bool CreateUploadRing() {
    for (UploadCtx& u : g_upload)
        if (FAILED(g_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                    IID_PPV_ARGS(&u.alloc))) ||
            FAILED(g_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, u.alloc,
                                               nullptr, IID_PPV_ARGS(&u.list))) ||
            FAILED(u.list->Close()))
            return false;
    return true;
}

void ReleaseUploadRing() {
    for (UploadCtx& u : g_upload) {
        if (u.list) { u.list->Release(); u.list = nullptr; }
        if (u.alloc) { u.alloc->Release(); u.alloc = nullptr; }
        u.fence = 0;
    }
    g_uploadNext = 0;
}

// SRV slots: one pool shared by our preview textures and by ImGui's atlas textures, which
// ImGui allocates through SrvAlloc and SrvFree below. A single privileged font slot cannot
// describe ImGui's atlas, which keeps up to two textures alive across a repack. Index 0 is not
// allocatable: it is the no-slot sentinel QueuePendingRelease uses for staging buffers, and
// the descriptor handed out when the pool is exhausted (see SrvAlloc). The allocatable range
// is 1..kTextureSlots.
struct TexSlot {
    // The owner is explicit rather than inferred from the resource and pointer fields: an
    // ImGui-owned slot is occupied with a resource we must never release, a state those two
    // fields cannot encode.
    enum class Owner : uint8_t { Free, Ours, Imgui, Pending };
    ID3D12Resource* res = nullptr;   // OUR resources only; ImGui owns its own
    UINT64 gpuPtr = 0;
    Owner  owner = Owner::Free;
};
TexSlot g_tex[kTextureSlots + 1];
int g_liveTex = 0;       // our textures created and not yet freed from the device
int g_releasingTex = 0;  // of those, released by the caller and waiting for their fence

// Deferred release: a resource may still be read by a submitted list, so it is freed once the
// fence passes its recorded value; slots recycle then too.
struct Pending {
    ID3D12Resource* res = nullptr;
    UINT slot = 0;          // 0 = nothing to recycle (staging buffers)
    UINT64 fenceValue = 0;
};

// The queue has no fixed size on purpose: a texture slot is bounded by kTextureSlots, but every
// CreateTexture also queues its staging buffer with slot 0, and N creates inside one fence
// window are N entries whatever N is; a fixed array bounds the same set twice in two units, and
// its overflow path would release a resource the GPU could still be reading. The only bound is
// how many resources one fence window produces, which is what the queue is for. Growth is
// self-limiting: ProcessPendingReleases compacts every frame, and a fence that stops advancing
// stops production too (the wait in CreateTexture takes the device-removed path before
// anything is queued).
std::vector<Pending> g_pending;   // live entries only; compacted as fences pass

// A fence value that is not known yet: the release waits for the NEXT frame submit, whose value
// StampNextSubmit writes. A texture released while a frame is being built may be read by that
// frame's draw list, which is submitted after this call and signals a value above g_lastSignaled;
// keying the release to g_lastSignaled would free it under the frame's own GPU work. UINT64_MAX
// never compares as passed, except on a removed device, where GetCompletedValue answers it and
// everything is released. A disabled overlay submits no more frames, so DisableOverlay stamps what
// waits and DestroyTexture keys later releases to g_lastSignaled directly.
constexpr UINT64 kNextSubmit = UINT64_MAX;
bool g_hasNextSubmit = false;

void QueuePendingRelease(ID3D12Resource* res, UINT slot, UINT64 fenceValue) {
    if (!res && !slot) return;
    if (slot && slot <= kTextureSlots) g_tex[slot].owner = TexSlot::Owner::Pending;
    if (fenceValue == kNextSubmit) g_hasNextSubmit = true;
    g_pending.push_back(Pending{ res, slot, fenceValue });
}

// Called right after a frame's submit signalled `value`: every release queued for "the next submit"
// is now keyed to it. Entries queued after the submit wait for the following frame's.
void StampNextSubmit(UINT64 value) {
    if (!g_hasNextSubmit) return;
    for (Pending& p : g_pending)
        if (p.fenceValue == kNextSubmit) p.fenceValue = value;
    g_hasNextSubmit = false;
}

// Descriptor arithmetic for a slot, in one place, so our textures and ImGui's agree about where
// a slot lives.
UINT SrvStride() {
    return g_device ? g_device->GetDescriptorHandleIncrementSize(
                          D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) : 0;
}
D3D12_CPU_DESCRIPTOR_HANDLE SlotCpu(UINT slot) {
    D3D12_CPU_DESCRIPTOR_HANDLE h = g_srvHeap->GetCPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<SIZE_T>(SrvStride()) * slot;
    return h;
}
D3D12_GPU_DESCRIPTOR_HANDLE SlotGpu(UINT slot) {
    D3D12_GPU_DESCRIPTOR_HANDLE h = g_srvHeap->GetGPUDescriptorHandleForHeapStart();
    h.ptr += static_cast<UINT64>(SrvStride()) * slot;
    return h;
}

// 0 means the pool is exhausted. A slot is reusable only once ProcessPendingReleases has
// cleared it, never while pending: recycling a descriptor under an in-flight draw is a
// correctness fault.
//
// The last kAtlasReserved free slots are ImGui's: ImGui's atlas keeps up to two textures alive across
// a repack, and a freed one stays Pending until its fence passes, so the atlas can need a few slots
// at once. Our uploads (forAtlas == false) are refused once only the reserve is left, so a caller
// that never releases cannot push the atlas onto the aliased reserve descriptor of SrvAlloc.
UINT AllocSlot(bool forAtlas) {
    UINT first = 0, freeCount = 0;
    for (UINT i = 1; i <= kTextureSlots; ++i)
        if (g_tex[i].owner == TexSlot::Owner::Free) {
            if (!first) first = i;
            ++freeCount;
        }
    if (!first) return 0;
    if (!forAtlas && freeCount <= kAtlasReserved) return 0;
    return first;
}

void ProcessPendingReleases() {
    if (!g_fence || g_pending.empty()) return;  // the common per-frame case
    const UINT64 done = g_fence->GetCompletedValue();
    size_t keep = 0;
    for (size_t i = 0; i < g_pending.size(); ++i) {
        const Pending p = g_pending[i];   // by value: the compaction writes behind i
        if (p.fenceValue > done) { g_pending[keep++] = p; continue; }
        if (p.res) p.res->Release();
        // A texture of ours (resource and slot; staging has no slot, ImGui's frees no resource) is gone
        // from the device only here, which is where the probe's count falls.
        if (p.res && p.slot) { --g_liveTex; --g_releasingTex; }
        // Only a slot still marked Pending is cleared, never a live entry reallocated in the
        // meantime.
        if (p.slot && p.slot <= kTextureSlots &&
            g_tex[p.slot].owner == TexSlot::Owner::Pending)
            g_tex[p.slot] = TexSlot{};
    }
    g_pending.resize(keep);
}

// ImGui's descriptor allocator, called from its UpdateTexture on create, and its Free
// counterpart on destroy.
void SrvAlloc(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE* outCpu,
              D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) {
    const UINT slot = AllocSlot(true);
    if (!slot) {
        // ImGui's callback has no failure channel and will write an SRV to whatever is returned.
        // Index 0 exists for this: a real descriptor inside our heap, so an exhausted pool aliases
        // a texture (visibly wrong) instead of scribbling outside the heap (a GPU fault).
        UE_LOGE("imgui_overlay: dx12 SRV pool exhausted (%u slots) -- ImGui texture "
                "aliases the reserve descriptor; some UI image will draw wrong",
                kTextureSlots);
        *outCpu = SlotCpu(0);
        *outGpu = SlotGpu(0);
        return;
    }
    g_tex[slot].owner  = TexSlot::Owner::Imgui;
    g_tex[slot].res    = nullptr;      // ImGui owns the resource, we own the slot
    g_tex[slot].gpuPtr = SlotGpu(slot).ptr;
    *outCpu = SlotCpu(slot);
    *outGpu = SlotGpu(slot);
}

void SrvFree(ImGui_ImplDX12_InitInfo*, D3D12_CPU_DESCRIPTOR_HANDLE,
             D3D12_GPU_DESCRIPTOR_HANDLE gpu) {
    for (UINT i = 1; i <= kTextureSlots; ++i)
        if (g_tex[i].owner == TexSlot::Owner::Imgui && g_tex[i].gpuPtr == gpu.ptr) {
            // Fence-deferred like ours: the descriptor may still be referenced by a submitted draw.
            // No resource, since it is ImGui's.
            QueuePendingRelease(nullptr, i, g_lastSignaled);
            return;
        }
}

void* CreateTextureFromBgra(const uint8_t* bgra, size_t bytes, unsigned w, unsigned h) {
    if (!g_live || g_disabled || !g_device || !g_queue || !detail::BgraBlockOk(bgra, bytes, w, h))
        return nullptr;

    // A slot whose release is still pending must not be handed out: that would overwrite a
    // shader-visible descriptor under an in-flight draw and then be wiped by
    // ProcessPendingReleases. AllocSlot answers Free only, from the same free list ImGui draws
    // from, and leaves the last kAtlasReserved free slots to ImGui's atlas.
    const UINT slot = AllocSlot(false);
    if (!slot) {
        static bool s_said = false;  // the render thread only
        if (!s_said) {
            s_said = true;
            UE_LOGW("imgui_overlay: dx12 texture slots exhausted (%u, %u kept for the atlas) -- this image "
                    "renders blank",
                    kTextureSlots, kAtlasReserved);
        }
        return nullptr;
    }

    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = w; td.Height = h; td.DepthOrArraySize = 1; td.MipLevels = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
    ID3D12Resource* tex = nullptr;
    if (FAILED(g_device->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &td,
                                                 D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                 IID_PPV_ARGS(&tex))) || !tex)
        return nullptr;

    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT numRows = 0; UINT64 rowBytes = 0, totalBytes = 0;
    g_device->GetCopyableFootprints(&td, 0, 1, 0, &fp, &numRows, &rowBytes, &totalBytes);
    D3D12_HEAP_PROPERTIES uhp{};
    uhp.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC ud{};
    ud.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    ud.Width = totalBytes; ud.Height = 1; ud.DepthOrArraySize = 1; ud.MipLevels = 1;
    ud.Format = DXGI_FORMAT_UNKNOWN;
    ud.SampleDesc.Count = 1;
    ud.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource* upload = nullptr;
    if (FAILED(g_device->CreateCommittedResource(&uhp, D3D12_HEAP_FLAG_NONE, &ud,
                                                 D3D12_RESOURCE_STATE_GENERIC_READ, nullptr,
                                                 IID_PPV_ARGS(&upload))) || !upload) {
        tex->Release();
        return nullptr;
    }
    uint8_t* mapped = nullptr;
    D3D12_RANGE noRead{0, 0};
    if (FAILED(upload->Map(0, &noRead, reinterpret_cast<void**>(&mapped))) || !mapped) {
        upload->Release(); tex->Release();
        return nullptr;
    }
    for (UINT y = 0; y < h; ++y)
        std::memcpy(mapped + static_cast<size_t>(fp.Footprint.RowPitch) * y,
                    bgra + static_cast<size_t>(w) * 4 * y, static_cast<size_t>(w) * 4);
    upload->Unmap(0, nullptr);

    // Queue-ordered upload: this list goes to the same queue before the frame's draw list, so the
    // copy needs no CPU wait to become visible. The one wait is on the previous copy of THIS ring
    // context before its allocator is reset: complete already unless the ring wrapped in one frame.
    UploadCtx& up = g_upload[g_uploadNext];
    if (!WaitFence(up.fence, "texture-upload")) {
        upload->Release(); tex->Release();
        return nullptr;
    }
    if (FAILED(up.alloc->Reset()) || FAILED(up.list->Reset(up.alloc, nullptr))) {
        upload->Release(); tex->Release();
        return nullptr;
    }
    g_uploadNext = (g_uploadNext + 1) % kUploadRing;
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = tex;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.SubresourceIndex = 0;
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource = upload;
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint = fp;
    up.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    D3D12_RESOURCE_BARRIER tb{};
    tb.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    tb.Transition.pResource = tex;
    tb.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    tb.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
    tb.Transition.StateAfter = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    up.list->ResourceBarrier(1, &tb);
    up.list->Close();
    ID3D12CommandList* ul[] = {up.list};
    g_queue->ExecuteCommandLists(1, ul);
    up.fence = ++g_lastSignaled;
    g_queue->Signal(g_fence, up.fence);
    QueuePendingRelease(upload, 0, up.fence);  // staging dies once the copy is done

    const D3D12_CPU_DESCRIPTOR_HANDLE cpu = SlotCpu(slot);
    const D3D12_GPU_DESCRIPTOR_HANDLE gpu = SlotGpu(slot);
    D3D12_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    srvd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvd.Texture2D.MipLevels = 1;
    g_device->CreateShaderResourceView(tex, &srvd, cpu);

    g_tex[slot].res    = tex;
    g_tex[slot].gpuPtr = gpu.ptr;
    g_tex[slot].owner  = TexSlot::Owner::Ours;
    ++g_liveTex;
    return reinterpret_cast<void*>(static_cast<uintptr_t>(gpu.ptr));
}

void* CreateTextureFromImageFile(const wchar_t* path, int* outW, int* outH) {
    if (!g_live || g_disabled || !path) return nullptr;
    std::vector<uint8_t> px;
    unsigned w = 0, h = 0;
    if (!detail::DecodeImageFileBgra(path, px, w, h)) return nullptr;
    void* id = CreateTextureFromBgra(px.data(), px.size(), w, h);
    if (id) {
        if (outW) *outW = static_cast<int>(w);
        if (outH) *outH = static_cast<int>(h);
    }
    return id;
}

void DestroyTexture(void* id) {
    if (!id) return;
    const UINT64 ptr = static_cast<UINT64>(reinterpret_cast<uintptr_t>(id));
    for (UINT i = 1; i <= kTextureSlots; ++i)
        if (g_tex[i].owner == TexSlot::Owner::Ours && g_tex[i].gpuPtr == ptr) {
            // The GPU may still be reading it, and so may the draw list of the frame being built:
            // release and recycle the slot once that frame's submit has passed the fence.
            // A disabled overlay submits nothing more, so only what was already submitted counts.
            QueuePendingRelease(g_tex[i].res, i, g_disabled ? g_lastSignaled : kNextSubmit);
            ++g_releasingTex;
            g_tex[i].res = nullptr;  // the slot is freed by ProcessPendingReleases
            return;
        }
}

TextureCounts Counts() { return {g_liveTex, g_releasingTex}; }

}  // namespace ui::overlay_backend::dx12
