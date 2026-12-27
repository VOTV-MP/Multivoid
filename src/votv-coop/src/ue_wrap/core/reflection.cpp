#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/walk_census.h"

#include <intrin.h>  // _ReturnAddress: a walk names its caller

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/scan_ledger.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sig_scan.h"

#include <windows.h>

#include <intrin.h>

#include <atomic>
#include <cwchar>
#include <string>
#include <vector>

namespace ue_wrap::reflection {
namespace {

// All version-specific knowledge lives in the profile, the porting surface.
namespace P = profile;
namespace O = profile::off;

using FNameToStringFn = void(__fastcall*)(const FName*, FString*);
using ProcessEventFn = void(__fastcall*)(void* self, void* function, void* params);

uintptr_t g_objArray = 0;
FNameToStringFn g_fnameToString = nullptr;

// The throttled count of IsLive calls that faulted reading a freed pointer. File-scope, so
// the SEH-guarded IsLive holds no local object needing unwinding. A fault means a cached
// UObject* was freed by GC, expected for a stale cache that then re-resolves; a high rate
// flags a lifetime issue.
std::atomic<uint64_t> g_isLiveFaultCount{0};
ProcessEventFn g_processEvent = nullptr;

}  // namespace

// The engine-heap allocator (EngineAlloc, EngineFree and the GMalloc slot) lives in
// ue_wrap/core/engine_heap.cpp; ResolveEngineHeap resolves the slot once, and Resolve calls it
// alongside the other primitives.
void ResolveEngineHeap();

uintptr_t ProcessEventAddr() { return reinterpret_cast<uintptr_t>(g_processEvent); }
uintptr_t FNameToStringAddr() { return reinterpret_cast<uintptr_t>(g_fnameToString); }
bool IsResolved() { return g_objArray && g_fnameToString && g_processEvent; }

bool Resolve() {
    namespace SL = ue_wrap::scan_ledger;
    if (!g_fnameToString) {
        const uintptr_t hit = FindPattern(P::kSigFNameToString);
        if (hit) g_fnameToString = reinterpret_cast<FNameToStringFn>(hit);
        SL::Record(SL::Scan::FNameToString, hit != 0);
    }
    if (!g_objArray) {
        const uintptr_t hit = FindPattern(P::kSigGUObjectArray);
        if (hit) {
            const int32_t disp = *reinterpret_cast<int32_t*>(hit + P::kGUObjArrayLeaDispOff);
            g_objArray = hit + P::kGUObjArrayLeaEndOff + disp;
        }
        SL::Record(SL::Scan::GUObjectArray, hit != 0);
    }
    if (!g_processEvent) {
        const uintptr_t hit = FindPattern(P::kSigProcessEvent);
        if (hit) g_processEvent = reinterpret_cast<ProcessEventFn>(hit);
        SL::Record(SL::Scan::ProcessEvent, hit != 0);
    }
    ResolveEngineHeap();  // &GMalloc (engine_heap.cpp) -- best-effort, not part of IsResolved()
    return IsResolved();
}

// The call path -- CallFunction, the coop-origin latch, the call census -- is
// src/ue_wrap/core/reflection_call.cpp.


uintptr_t ObjectArrayAddress() { return g_objArray; }

int32_t NumObjects() {
    if (!g_objArray) return 0;
    return *reinterpret_cast<int32_t*>(g_objArray + O::FUObjectArray_ObjObjects + O::Chunk_NumElements);
}

namespace {
// The address of the FUObjectItem (Object, Flags, Cluster, Serial) for a slot, or null when
// the index is out of range or the chunk unallocated.
uint8_t* ItemAt(int32_t index) {
    if (!g_objArray || index < 0) return nullptr;
    const uintptr_t objObjects = g_objArray + O::FUObjectArray_ObjObjects;
    if (index >= *reinterpret_cast<int32_t*>(objObjects + O::Chunk_NumElements)) return nullptr;
    auto** chunks = *reinterpret_cast<uint8_t***>(objObjects + O::Chunk_Objects);
    if (!chunks) return nullptr;
    uint8_t* chunk = chunks[index / O::ElemsPerChunk];
    if (!chunk) return nullptr;
    return chunk + static_cast<size_t>(index % O::ElemsPerChunk) * O::FUObjectItem_Stride;
}
}  // namespace

void* ObjectAt(int32_t index) {
    uint8_t* item = ItemAt(index);
    return item ? *reinterpret_cast<void**>(item) : nullptr;  // the object pointer is the item's first member
}

namespace {
// The slot whose RootSet bit belongs to `obj`, or null if the slot is empty or recycled to
// another object. The identity check matters on the clear path: un-rooting a pointer whose
// slot has been handed to someone else would clear an innocent object's bit.
uint8_t* RootFlagSlotFor(void* obj) {
    if (!obj) return nullptr;
    // SEH around the deref, the shape IsLive uses and for the same reason: this reads the
    // object's own memory, and the one caller that can arrive with a freed pointer is a GcPin
    // destructor at process teardown. A fault there means the object is gone and the un-root is
    // moot: answer no slot rather than die in a CRT terminator under the loader lock.
    int32_t idx;
    __try {
        idx = *reinterpret_cast<int32_t*>(
            reinterpret_cast<uint8_t*>(obj) + O::UObject_InternalIndex);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
    uint8_t* item = ItemAt(idx);
    if (!item || *reinterpret_cast<void**>(item) != obj) return nullptr;
    return item;
}
}  // namespace

bool AddToRoot(void* obj) {
    uint8_t* item = RootFlagSlotFor(obj);
    if (!item) return false;
    int32_t& flags = *reinterpret_cast<int32_t*>(item + O::FUObjectItem_Flags);
    flags |= slot_flags::RootSet;
    return true;
}

bool RemoveFromRoot(void* obj) {
    uint8_t* item = RootFlagSlotFor(obj);
    if (!item) return false;
    int32_t& flags = *reinterpret_cast<int32_t*>(item + O::FUObjectItem_Flags);
    flags &= ~slot_flags::RootSet;
    return true;
}

bool MarkPendingKill(void* obj) {
    uint8_t* item = RootFlagSlotFor(obj);
    if (!item) return false;
    // An actor, or a component, goes through DestroyActor: its level and its owner hold it. Asked by the
    // names up its class chain, bounded, so it needs neither class looked up.
    void* cls = ClassOf(obj);
    for (int hops = 0; hops < 64 && cls; ++hops, cls = SuperStructOf(cls)) {
        const FName name = NameOf(cls);
        if (NameEquals(name, L"Actor") || NameEquals(name, L"ActorComponent")) return false;
    }
    auto* flags = reinterpret_cast<volatile long*>(item + O::FUObjectItem_Flags);
    if (*flags & slot_flags::RootSet) return false;
    _InterlockedOr(flags, slot_flags::PendingKill);  // the engine's SetPendingKill is an interlocked OR too
    return true;
}

int32_t SlotIndexOf(void* obj) {
    if (!obj) return -1;
    // Dereferences obj; the caller guarantees it is mapped (see the header).
    return *reinterpret_cast<int32_t*>(
        reinterpret_cast<uint8_t*>(obj) + O::UObject_InternalIndex);
}

namespace {
// The item of the slot at `index` when it holds `obj`, else null. It reads only the array, never the object's possibly freed
// memory: a purged or recycled slot no longer points back at obj, so the compare fails cleanly.
uint8_t* ItemHolding(void* obj, int32_t index) {
    if (!obj || index < 0) return nullptr;
    uint8_t* item = ItemAt(index);
    return item && *reinterpret_cast<void**>(item) == obj ? item : nullptr;
}

// The slot check alone is not enough across a level transition: an actor being torn down is flagged PendingKill, then
// Unreachable, yet occupies its slot until the purge completes, and calling a UFunction on it is a use-after-free. Those
// flags read as not live (the UE4.27 internal flag values, the same guard UE4SS uses).
bool Unflagged(const uint8_t* item) {
    return (*reinterpret_cast<const int32_t*>(item + O::FUObjectItem_Flags) & slot_flags::Dying) == 0;
}

int32_t SerialIn(const uint8_t* item) {
    return *reinterpret_cast<const int32_t*>(item + O::FUObjectItem_SerialNumber);
}

// The slot's serial, allocated if it has none; 0 for an unmapped index.
int32_t AllocateSerial(int32_t index) {
    if (index < 0) return 0;
    uint8_t* item = ItemAt(index);
    if (!item) return 0;
    // The engine's FUObjectArray::AllocateSerialNumber, step for step: keep an existing serial, else
    // draw the next from the master counter and install it unless another thread got there first.
    auto* slot = reinterpret_cast<volatile long*>(item + O::FUObjectItem_SerialNumber);
    const long have = *slot;
    if (have != 0) return have;
    const long fresh = ::InterlockedIncrement(
        reinterpret_cast<volatile long*>(g_objArray + O::FUObjectArray_MasterSerialNumber));
    const long was = ::InterlockedCompareExchange(slot, fresh, 0);
    return was != 0 ? was : fresh;
}
}  // namespace

SlotId SlotOf(void* obj) {
    if (!obj) return {};
    const int32_t index = SlotIndexOf(obj);
    return {index, AllocateSerial(index)};
}

int32_t InternalFlagsOf(void* obj) {
    if (!obj) return 0;
    // Dereferences obj for its index; the caller guarantees it is mapped.
    uint8_t* item = ItemAt(*reinterpret_cast<int32_t*>(
        reinterpret_cast<uint8_t*>(obj) + O::UObject_InternalIndex));
    if (!item || *reinterpret_cast<void**>(item) != obj) return 0;  // slot empty/recycled
    return *reinterpret_cast<int32_t*>(item + O::FUObjectItem_Flags);
}

bool IsLiveAt(void* obj, SlotId id) {
    const uint8_t* item = ItemHolding(obj, id.index);
    return item && SerialIn(item) == id.serial && Unflagged(item);
}

bool IsSlotStill(void* obj, SlotId id) {
    const uint8_t* item = ItemHolding(obj, id.index);
    return item && SerialIn(item) == id.serial;
}

void* ResolveWeakObject(int32_t internalIdx, int32_t serial) {
    if (internalIdx < 0 || serial == 0) return nullptr;
    uint8_t* item = ItemAt(internalIdx);
    if (!item) return nullptr;
    if (*reinterpret_cast<int32_t*>(item + O::FUObjectItem_SerialNumber) != serial)
        return nullptr;                       // slot recycled -- a different object lives here
    const int32_t flags = *reinterpret_cast<int32_t*>(item + O::FUObjectItem_Flags);
    if ((flags & slot_flags::Dying) != 0) return nullptr;
    return *reinterpret_cast<void**>(item);
}

int32_t SlotFlags(int32_t internalIdx) {
    if (internalIdx < 0) return 0;
    uint8_t* item = ItemAt(internalIdx);
    return item ? *reinterpret_cast<int32_t*>(item + O::FUObjectItem_Flags) : 0;
}

namespace {
// The cold path: log one IsLive fault with the caller attributed module-relative, so a fault
// names its call site rather than IsLive itself (a co-resident crash reporter surfaces the
// absorbed fault as a crash naming only IsLive). The first 16 faults log unconditionally, so a
// burst names every site, then one per thousand.
void ReportIsLiveFault(void* obj, void* caller) {
    const uint64_t n = g_isLiveFaultCount.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n > 16 && (n % 1000) != 0) return;
    char path[MAX_PATH] = {};
    const char* base = "?";
    uintptr_t off = reinterpret_cast<uintptr_t>(caller);
    HMODULE h = nullptr;
    if (::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                 GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCSTR>(caller), &h) &&
        h && ::GetModuleFileNameA(h, path, sizeof(path))) {
        base = path;
        for (const char* p = path; *p; ++p)
            if (*p == '\\' || *p == '/') base = p + 1;
        off -= reinterpret_cast<uintptr_t>(h);
    }
    UE_LOGW("reflection: IsLive caught AV reading freed pointer %p (fault #%llu, caller %s+0x%llX) -- reporting not-live",
            obj, static_cast<unsigned long long>(n), base,
            static_cast<unsigned long long>(off));
}
}  // namespace

bool IsLive(void* obj) {
    if (!obj) return false;
    void* const caller = _ReturnAddress();  // captured at entry: _ReturnAddress is unreliable inside an __except funclet
    // SEH guards the one read of the object's own memory. IsLive is the primitive for checking a
    // cached UObject* that may have been purged (the local player cache, held props, cached
    // singletons): when the purge has freed and unmapped it, the index read faults, and the fault
    // is caught and reported as not live, so the caller's clear-and-rescan path runs instead of
    // crashing and the per-tick re-fault loop ends (a bare read aborted the whole tick task before
    // the caller could clear its cache, and the same dead pointer re-faulted every tick). Faults
    // are surfaced, throttled, never hidden. An address a new object was born at reads as that
    // object, live: this says only that SOME live object stands at `obj`. A holder that must know
    // it is the one it kept keeps the slot's serial too (CachedObjRef).
    int32_t idx;
    __try {
        idx = *reinterpret_cast<int32_t*>(
            reinterpret_cast<uint8_t*>(obj) + O::UObject_InternalIndex);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ReportIsLiveFault(obj, caller);
        return false;
    }
    const uint8_t* item = ItemHolding(obj, idx);
    return item && Unflagged(item);
}

const FName& NameOf(void* uobject) {
    return *reinterpret_cast<FName*>(reinterpret_cast<uint8_t*>(uobject) + O::UObject_NamePrivate);
}

void* ClassOf(void* uobject) {
    return *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(uobject) + O::UObject_ClassPrivate);
}

void* OuterOf(void* uobject) {
    return *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(uobject) + O::UObject_OuterPrivate);
}

namespace {
// Render `name` into the per-thread scratch FString and return its characters and length, or
// null on failure. What is reused across calls is the scratch HEADER, never its buffer:
// FName::ToString allocates a fresh engine buffer every call, which the body frees on the next
// render. So this is the primitive that keeps the engine heap FLAT under ToString, NameEquals and
// NameStartsWith -- one alloc and one free per render, no growth, nothing on the CRT heap -- and
// it is not free. A caller comparing names in a loop should count renders, not assume none. The
// pointer is valid until the next render on this thread.
const wchar_t* RenderNameToScratch(const FName& name, int& lenOut) {
    lenOut = 0;
    if (!g_fnameToString) return nullptr;
    // Thread-local, so two threads rendering names never race one FString.
    thread_local FString scratch{nullptr, 0, 0};
    // FName::ToString does not reuse the caller's buffer: it drops the data pointer without
    // freeing and allocates a fresh engine buffer every call, so the previous render's buffer is
    // orphaned unless freed here. This is the hot name primitive (every NameEquals, ToString and
    // FindFunction goes through it), and the unfreed orphan was a multi-megabyte-per-second
    // engine-heap leak. A no-op until GMalloc is resolved.
    if (scratch.Data) {
        EngineFree(scratch.Data);
        scratch.Data = nullptr;
        scratch.Max = 0;
    }
    scratch.Num = 0;
    g_fnameToString(&name, &scratch);
    if (!scratch.Data || scratch.Num <= 0) return nullptr;
    int len = scratch.Num;
    if (scratch.Data[len - 1] == L'\0') --len;  // Num counts the null terminator
    if (len <= 0) return nullptr;
    lenOut = len;
    return scratch.Data;
}
}  // namespace

std::wstring ToString(const FName& name) {
    int len = 0;
    const wchar_t* s = RenderNameToScratch(name, len);
    if (!s) return L"";
    return std::wstring(s, s + len);
}

namespace {
// Only plain values inside the __try, so no object with a destructor is unwound by the handler.
bool RenderNameGuarded(const FName& name, const wchar_t** sOut, int* lenOut) {
    __try {
        *sOut = RenderNameToScratch(name, *lenOut);
        return *sOut != nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
}  // namespace

bool TryToString(const FName& name, std::wstring& out) {
    out.clear();
    const wchar_t* s = nullptr;
    int len = 0;
    if (!RenderNameGuarded(name, &s, &len)) return false;
    out.assign(s, s + len);
    return true;
}

// Name comparisons are case-insensitive: engine FNames compare by ComparisonIndex, and the
// rendered string carries whatever casing was registered first in the process, so a
// case-sensitive compare would make by-name lookups depend on package load order (a
// FindFunction once returned null all session because an earlier class had registered the
// name in another case). Two engine names never differ only by case, so insensitive matching
// is strictly more correct.
bool NameEquals(const FName& name, const wchar_t* expected) {
    if (!expected) return false;
    int len = 0;
    const wchar_t* s = RenderNameToScratch(name, len);
    if (!s) return expected[0] == L'\0';
    const size_t elen = ::wcslen(expected);
    return elen == static_cast<size_t>(len) && ::_wcsnicmp(s, expected, elen) == 0;
}

bool NameStartsWith(const FName& name, const wchar_t* prefix) {
    if (!prefix) return false;
    int len = 0;
    const wchar_t* s = RenderNameToScratch(name, len);
    if (!s) return prefix[0] == L'\0';
    const size_t plen = ::wcslen(prefix);
    return plen <= static_cast<size_t>(len) && ::_wcsnicmp(s, prefix, plen) == 0;
}

std::wstring ClassNameOf(void* uobject) {
    void* cls = uobject ? ClassOf(uobject) : nullptr;
    if (!cls) return L"";
    return ToString(NameOf(cls));
}

// The finders by name and the class cache their walks share are reflection_find.cpp.

std::vector<ObjectRef> ChildObjectsOf(void* outer) {
    std::vector<ObjectRef> out;
    if (!outer) return out;
    const walk_census::ArrayWalk walk(_ReturnAddress());
    const int32_t n = NumObjects();
    for (int32_t i = 0; i < n; ++i) {
        void* obj = ObjectAt(i);
        if (!obj || OuterOf(obj) != outer) continue;
        out.push_back({ToString(NameOf(obj)), ClassNameOf(obj), obj});
    }
    return out;
}

void* SuperStructOf(void* cls) {
    if (!cls) return nullptr;
    return *reinterpret_cast<void**>(
        reinterpret_cast<uint8_t*>(cls) + O::UStruct_SuperStruct);
}

bool IsDescendantOfAny(void* cls, void* const* bases, size_t nBases, int maxHops) {
    if (!cls || !bases || nBases == 0) return false;
    for (int hops = 0; hops < maxHops && cls; ++hops) {
        for (size_t i = 0; i < nBases; ++i) {
            if (bases[i] && bases[i] == cls) return true;
        }
        cls = *reinterpret_cast<void**>(
            reinterpret_cast<uint8_t*>(cls) + O::UStruct_SuperStruct);
    }
    return false;
}

// The FProperty and FField walkers live in reflection_props.cpp.

// The boot's health checks and the probe of UStruct::SuperStruct are reflection_health.cpp.

}  // namespace ue_wrap::reflection
