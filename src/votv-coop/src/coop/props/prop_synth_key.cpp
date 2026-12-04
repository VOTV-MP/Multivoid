// coop/props/prop_synth_key.cpp -- see coop/props/prop_synth_key.h.

#include "coop/props/prop_synth_key.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <random>
#include <unordered_map>

namespace coop::prop_synth_key {
namespace {

namespace P = ue_wrap::profile;
namespace R = ue_wrap::reflection;

std::atomic<uint64_t> g_synthKeyCounter{0};

// Per-class setKey UFunction cache. setKey is a BP UFunction declared by Aprop_C,
// actor_save_C, actorChipPile_C and prop_garbageClump_C, but NOT by their subclasses:
// trashBitsPile_C takes it from actor_save_C, and the erie and wetConcrete variants from
// their own parents. R::FindFunction matches the EXACT owner and climbs no SuperStruct
// chain, so a lookup starting at one of those subclasses finds nothing. Resolve by
// CLIMBING to the nearest declaring ancestor; cache per STARTING class, a null included,
// so a miss is not re-walked.
std::mutex g_setKeyFnMutex;
std::unordered_map<void*, void*> g_setKeyFnByClass;

}  // namespace

void* ResolveSetKeyFn(void* cls) {
    if (!cls) return nullptr;
    std::lock_guard<std::mutex> lk(g_setKeyFnMutex);
    auto it = g_setKeyFnByClass.find(cls);
    if (it != g_setKeyFnByClass.end()) return it->second;
    void* fn = nullptr;
    void* hop = cls;
    for (int i = 0; i < 16 && hop && !fn; ++i) {
        fn = R::FindFunction(hop, P::name::PropSetKeyFn);  // "setKey"
        hop = R::SuperStructOf(hop);
    }
    g_setKeyFnByClass[cls] = fn;
    return fn;
}

std::wstring EnsureKeyForBroadcast(void* self, const std::wstring& currentKey,
                                   bool mintForAprop) {
    if (!currentKey.empty() && currentKey != L"None") return currentKey;
    if (!mintForAprop && ue_wrap::prop::IsDescendantOfProp(self)) {
        // Aprop_C: trust the BP's own UCS to mint. Skip. (mintForAprop bypasses
        // this for the auto-grabbed trash-collect item whose UCS hasn't minted.)
        return currentKey;
    }
    if (!ue_wrap::prop::IsKeyedInteractable(self)) return currentKey;
    void* cls = R::ClassOf(self);
    void* setKeyFn = ResolveSetKeyFn(cls);
    if (!setKeyFn) {
        UE_LOGW("synth-key: setKey UFunction not found on '%ls' -- cannot mint",
                R::ClassNameOf(self).c_str());
        return currentKey;
    }
    const uint64_t n = g_synthKeyCounter.fetch_add(1, std::memory_order_relaxed) + 1;
    const uint32_t ptrLow32 = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(self));
    wchar_t buf[64];
    swprintf(buf, 64, L"cs_%08x_%llu", ptrLow32, static_cast<unsigned long long>(n));
    const R::FName keyFName = ue_wrap::fname_utils::StringToFName(buf);
    if (keyFName.ComparisonIndex == 0) {
        UE_LOGW("synth-key: StringToFName('%ls') -> NAME_None; cannot mint", buf);
        return currentKey;
    }
    ue_wrap::ParamFrame sk(setKeyFn);
    if (!sk.SetRaw(L"Key", &keyFName, sizeof(keyFName))) {
        UE_LOGW("synth-key: setKey 'Key' param not found on '%ls'",
                R::ClassNameOf(self).c_str());
        return currentKey;
    }
    if (!ue_wrap::Call(self, sk)) {
        UE_LOGW("synth-key: setKey ProcessEvent call failed on '%ls'",
                R::ClassNameOf(self).c_str());
        return currentKey;
    }
    UE_LOGI("synth-key: minted '%ls' for actor %p class='%ls'",
            buf, self, R::ClassNameOf(self).c_str());
    // Return the LIVE key by re-read rather than the one just asked for, so a write
    // that did not take gives the caller what is actually on the actor.
    return ue_wrap::prop::GetInteractableKeyString(self);
}

std::wstring RandomKeyString() {
    // Random, not counter-based like cs_: the key persists into the game's save for an actor that
    // lives to one, so it must stay unique across boots -- a counter restarting at 0 could re-mint
    // a key already baked into an older record. 64 random bits is collision-free at this project's
    // key volumes. The callers are game-thread, but the RNG stays mutex-guarded for the cost of
    // nothing.
    static std::mutex sRngMutex;
    uint64_t r;
    {
        std::lock_guard<std::mutex> lk(sRngMutex);
        static std::mt19937_64 sRng([] {
            std::random_device rd;
            return (static_cast<uint64_t>(rd()) << 32) ^ static_cast<uint64_t>(rd()) ^
                   static_cast<uint64_t>(
                       std::chrono::steady_clock::now().time_since_epoch().count());
        }());
        r = sRng();
    }
    wchar_t buf[64];
    swprintf(buf, 64, L"rk_%016llx", static_cast<unsigned long long>(r));
    return buf;
}

std::wstring MintFreshKeyForDuplicate(void* self) {
    if (!self) return L"";
    void* cls = R::ClassOf(self);
    // ResolveSetKeyFn climbs to the nearest declaring ancestor itself: the leaf for
    // actorChipPile and prop_garbageClump, actor_save_C for trashBitsPile, Aprop_C for
    // the prop lineage.
    void* setKeyFn = ResolveSetKeyFn(cls);
    if (!setKeyFn) {
        UE_LOGW("synth-key: rekey -- setKey UFunction not found on '%ls' (nor any SuperStruct ancestor) -- cannot re-key duplicate",
                R::ClassNameOf(self).c_str());
        return L"";
    }
    const std::wstring fresh = RandomKeyString();
    const wchar_t* buf = fresh.c_str();
    const R::FName keyFName = ue_wrap::fname_utils::StringToFName(buf);
    if (keyFName.ComparisonIndex == 0) {
        UE_LOGW("synth-key: rekey StringToFName('%ls') -> NAME_None; cannot re-key", buf);
        return L"";
    }
    ue_wrap::ParamFrame sk(setKeyFn);
    if (!sk.SetRaw(L"Key", &keyFName, sizeof(keyFName))) {
        UE_LOGW("synth-key: rekey setKey 'Key' param not found on '%ls'",
                R::ClassNameOf(self).c_str());
        return L"";
    }
    if (!ue_wrap::Call(self, sk)) {
        UE_LOGW("synth-key: rekey setKey ProcessEvent call failed on '%ls'",
                R::ClassNameOf(self).c_str());
        return L"";
    }
    // Confirm by re-read: return the actual live key (L"" if the write did not take).
    const std::wstring got = ue_wrap::prop::GetInteractableKeyString(self);
    return (got == buf) ? got : L"";
}

bool IsUnmintedPlank(void* self) {
    static void* s_plank = nullptr;
    if (!s_plank) s_plank = ue_wrap::object_index::ClassByName(L"customPlank_C");
    for (void* c = self && s_plank ? R::ClassOf(self) : nullptr; c; c = R::SuperStructOf(c))
        if (c == s_plank) return true;
    return false;
}

}  // namespace coop::prop_synth_key
