// ue_wrap/engine/sound_device_ids.cpp -- see ue_wrap/engine/sound_device_ids.h.

#include "ue_wrap/engine/sound_device_ids.h"

#include "ue_wrap/core/hook.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <new>

namespace ue_wrap::sound_device_ids {
namespace {

// The system's own shapes (dsound.h), spelled here so the header and its import library stay out of the build.
using DeviceFn = BOOL(CALLBACK*)(GUID* id, const wchar_t* name, const wchar_t* module, void* context);
using ListFn   = HRESULT(WINAPI*)(DeviceFn callback, void* context);

ListFn g_listPlayback = nullptr, g_listRecording = nullptr;  // the trampolines
Drill  g_drill = Drill::Off;                                 // written before the detours stand

struct Node {
    GUID  id;
    Node* next;
};
std::mutex       g_lock;      // the audio thread lists, and nothing says only it does
Node*            g_kept = nullptr;
std::atomic<int> g_keptCount{0}, g_recordingPagesFreed{0};

// The copy of `id` that lives as long as the process; `id` itself when there is no memory for one.
GUID* Keep(GUID* id) {
    std::lock_guard<std::mutex> hold(g_lock);
    for (Node* n = g_kept; n; n = n->next)
        if (std::memcmp(&n->id, id, sizeof(GUID)) == 0) return &n->id;
    Node* const n = new (std::nothrow) Node{*id, g_kept};
    if (!n) return id;
    g_kept = n;
    g_keptCount.fetch_add(1, std::memory_order_relaxed);
    return &n->id;
}

// One listing: the caller's callback and context, and the pages a drill lent for it.
struct Listing {
    static constexpr int kPages = 64;
    DeviceFn callback;
    void*    context;
    void*    pages[kPages];
    int      pageCount;
};

GUID* InOwnPage(Listing& listing, const GUID& id) {
    void* const page = listing.pageCount < Listing::kPages
                           ? ::VirtualAlloc(nullptr, sizeof(GUID), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE) : nullptr;
    if (!page) return nullptr;
    listing.pages[listing.pageCount++] = page;
    std::memcpy(page, &id, sizeof(GUID));
    return static_cast<GUID*>(page);
}

BOOL CALLBACK OnDevice(GUID* id, const wchar_t* name, const wchar_t* module, void* context) {
    Listing& listing = *static_cast<Listing*>(context);
    if (id && g_drill != Drill::Off)
        if (GUID* const lent = InOwnPage(listing, *id)) id = lent;
    if (id && g_drill != Drill::FreedNoCopy) id = Keep(id);
    return listing.callback(id, name, module, listing.context);
}

HRESULT List(ListFn system, DeviceFn callback, void* context, int& pagesFreed) {
    if (!callback) return system(callback, context);  // the system's own refusal
    Listing listing;
    listing.callback = callback;
    listing.context = context;
    listing.pageCount = 0;
    const HRESULT answer = system(&OnDevice, &listing);
    for (int i = 0; i < listing.pageCount; ++i)
        if (::VirtualFree(listing.pages[i], 0, MEM_RELEASE)) ++pagesFreed;
    return answer;
}

HRESULT WINAPI ListPlayback(DeviceFn callback, void* context) {
    int pagesFreed = 0;
    return List(g_listPlayback, callback, context, pagesFreed);
}

HRESULT WINAPI ListRecording(DeviceFn callback, void* context) {
    int pagesFreed = 0;
    const HRESULT answer = List(g_listRecording, callback, context, pagesFreed);
    g_recordingPagesFreed.fetch_add(pagesFreed, std::memory_order_relaxed);
    static std::atomic<bool> said{false};
    if (!said.exchange(true, std::memory_order_relaxed))
        UE_LOGI("sound_device_ids: the game listed the sound devices, %d id(s) kept for it", Kept());
    return answer;
}

bool Detour(HMODULE library, const char* name, ListFn detour, ListFn& trampoline) {
    void* const target = library ? reinterpret_cast<void*>(::GetProcAddress(library, name)) : nullptr;
    if (target && hook::Install(target, reinterpret_cast<void*>(detour), reinterpret_cast<void**>(&trampoline))) return true;
    UE_LOGE("sound_device_ids: %s was not %s -- the game may crash as a world loads, as it does without the mod", name,
            target ? "detoured" : "found");
    return false;
}

}  // namespace

bool Install(Drill drill) {
    if (!hook::Init()) return false;
    g_drill = drill;
    HMODULE const library = ::GetModuleHandleW(L"dsound.dll");  // the game's exe imports it
    const bool playback = Detour(library, "DirectSoundEnumerateW", &ListPlayback, g_listPlayback);
    const bool recording = Detour(library, "DirectSoundCaptureEnumerateW", &ListRecording, g_listRecording);
    if (playback && recording) UE_LOGI("sound_device_ids: the ids of the sound devices are kept for the game");
    return playback && recording;
}

int Kept() { return g_keptCount.load(std::memory_order_relaxed); }

int RecordingPagesFreed() { return g_recordingPagesFreed.load(std::memory_order_relaxed); }

}  // namespace ue_wrap::sound_device_ids
