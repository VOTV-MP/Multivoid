// ui/overlay_backend_handles.cpp -- the table behind the texture handles the overlay gives its callers.
//
// A backend's own handle for a texture is reused the moment the texture is gone: a DX12 descriptor
// address is the slot's, a Vulkan handle is the address of an ImTextureData the allocator hands out
// again, a DX11 one is the address of an SRV. A caller that releases a handle twice, or keeps an old
// copy, would then retire a NEW texture that took its place. So the caller never holds the backend's
// handle: it holds an index and a generation issued here, and a release of anything that is not live
// is answered with null and touches nothing. Render thread only (the dispatcher gates the entries).

#include "overlay_backend_internal.h"

#include <cstdint>
#include <vector>

namespace ui::overlay_backend::detail::handles {
namespace {

struct Entry {
    void*    native = nullptr;
    uint32_t gen = 1;       // never 0: a handle's high half is 0 only for a forged one
    bool     live = false;
};

// An upper bound well over what any backend holds (DX12 256 slots, Vulkan 64), so a runaway caller is
// refused here rather than growing the table without end.
constexpr size_t kMaxHandles = 4096;

std::vector<Entry>    g_entries;
std::vector<uint32_t> g_free;   // indexes of dead entries, reused with their generation already stepped

void* Encode(uint32_t index, uint32_t gen) {
    return reinterpret_cast<void*>((static_cast<std::uintptr_t>(gen) << 32) | (static_cast<std::uintptr_t>(index) + 1));
}

// The live entry a handle names, or null for a stale, released, forged or null one.
Entry* Find(void* handle, uint32_t* outIndex) {
    const std::uintptr_t v = reinterpret_cast<std::uintptr_t>(handle);
    const uint32_t low = static_cast<uint32_t>(v & 0xFFFFFFFFu);
    const uint32_t gen = static_cast<uint32_t>(v >> 32);
    if (low == 0 || low > g_entries.size()) return nullptr;
    Entry& e = g_entries[low - 1];
    if (!e.live || e.gen != gen) return nullptr;
    if (outIndex) *outIndex = low - 1;
    return &e;
}

}  // namespace

void* Issue(void* native) {
    if (!native) return nullptr;
    uint32_t index;
    if (!g_free.empty()) {
        index = g_free.back();
        g_free.pop_back();
    } else {
        if (g_entries.size() >= kMaxHandles) return nullptr;
        index = static_cast<uint32_t>(g_entries.size());
        g_entries.push_back(Entry{});
    }
    Entry& e = g_entries[index];
    e.native = native;
    e.live = true;
    return Encode(index, e.gen);
}

void* Native(void* handle) {
    const Entry* e = Find(handle, nullptr);
    return e ? e->native : nullptr;
}

void* Retire(void* handle) {
    uint32_t index = 0;
    Entry* e = Find(handle, &index);
    if (!e) return nullptr;
    void* native = e->native;
    e->native = nullptr;
    e->live = false;
    if (++e->gen == 0) e->gen = 1;
    g_free.push_back(index);
    return native;
}

}  // namespace ui::overlay_backend::detail::handles
