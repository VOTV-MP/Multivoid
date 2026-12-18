// ue_wrap/engine/save_to_slot_hook.cpp -- see the header.

#include "ue_wrap/engine/save_to_slot_hook.h"

#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/hook.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/scan_ledger.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/core/sig_scan.h"

#include <windows.h>  // SEH (__try/__except) -- the firewall around the two seams

#include <atomic>
#include <cstdint>

namespace ue_wrap::save_to_slot_hook {

namespace R = ue_wrap::reflection;
namespace prof = ue_wrap::profile;

namespace {

// Signature of the hooked engine fn:
//   bool UGameplayStatics::SaveGameToSlot(USaveGame* obj, const FString& slot, int32 idx)
// x64: obj=RCX, &slot=RDX (FString*), idx=R8. Returns bool in AL.
using SaveGameToSlotFn = bool(__fastcall*)(void* saveGameObject, void* slotNameFStr,
                                           int32_t userIndex);

// Trampoline to the un-hooked SaveGameToSlot; call it to perform a real save. The name says
// trampoline because that is what this points at -- MinHook's own 64-byte slot, not the engine's
// function -- and freeing the slot corrupts it in place; see hook.h, "Retirement".
SaveGameToSlotFn g_saveGameToSlotTrampoline = nullptr;

// The world-save container UClass (saveSlot_C), published before the detour is armed and again each time it is listed anew
// (class_ready): a stale pointer would read every world save as "not a world save".
std::atomic<void*> g_saveSlotClass{nullptr};

// saveSlot_C is loaded, and again each time it is listed anew; gone says the class is no more, so no object reads as a world save
// against a class that left.
bool OnSaveSlotReady(void*, void* const* classes) {
    g_saveSlotClass.store(classes[0], std::memory_order_release);
    UE_LOGI("save_to_slot_hook: saveSlot_C resolved (%p)", classes[0]);
    return true;
}

void OnSaveSlotGone(void*) { g_saveSlotClass.store(nullptr, std::memory_order_release); }

class_ready::Group* g_saveSlotGroup = nullptr;

std::atomic<Gate>    g_gate{nullptr};
std::atomic<Written> g_written[kMaxWritten] = {};

// Install answered for good: armed, or the signature is stale for this build.
std::atomic<bool> g_done{false};
bool g_armed = false;

// UE4 FString layout (TArray<TCHAR>): {TCHAR* Data; int32 Num; int32 Max}. Data is
// null-terminated.
struct FStringView {
    const wchar_t* Data;
    int32_t Num;
    int32_t Max;
};

const wchar_t* SlotOf(void* slotNameFStr) {
    const auto* fstr = static_cast<const FStringView*>(slotNameFStr);
    return (fstr && fstr->Data && fstr->Num > 0) ? fstr->Data : L"";
}

enum class Verdict { NotWorld, Write, Cancel };

Verdict Decide(void* saveGameObject, void* slotNameFStr) {
    void* cls = saveGameObject ? R::ClassOf(saveGameObject) : nullptr;
    void* saveSlotCls = g_saveSlotClass.load(std::memory_order_acquire);
    if (!cls || !saveSlotCls || !R::IsDescendantOfAny(cls, &saveSlotCls, 1))
        return Verdict::NotWorld;
    const Gate gate = g_gate.load(std::memory_order_acquire);
    return (!gate || gate(saveGameObject, SlotOf(slotNameFStr))) ? Verdict::Write : Verdict::Cancel;
}

// A fault absorbed by a seam is said, the first few times: a gate that faults cancels every world
// save of a host, and nobody would know why it stopped saving.
void LogSeamFault(const char* seam, unsigned long code, int subscriber = -1) {
    static std::atomic<int> s_said{0};
    if (s_said.fetch_add(1, std::memory_order_relaxed) < 5)
        UE_LOGE("save_to_slot_hook: the %s seam FAULTED (exception 0x%08lX, subscriber %d) -- %s", seam, code,
                subscriber, seam[0] == 'g' ? "this world save is cancelled" : "the other subscribers still run");
}

// The two seams run inside SEH-only frames (no C++ objects to unwind, so the __try is legal). The
// engine's own write is NOT inside one: a fault in the engine's save is the engine's to raise,
// not ours to turn into a save that quietly failed.
Verdict DecideSEH(void* saveGameObject, void* slotNameFStr) {
    __try {
        return Decide(saveGameObject, slotNameFStr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LogSeamFault("gate", GetExceptionCode());
        return Verdict::Cancel;  // faulted deciding -> do not write
    }
}

// One subscriber per frame, so a fault in one is named and the later ones still hear the write.
void NotifyOneSEH(Written w, int index, void* saveGameObject, void* slotNameFStr) {
    __try {
        w(saveGameObject, SlotOf(slotNameFStr));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LogSeamFault("written", GetExceptionCode(), index);
    }
}

void Notify(void* saveGameObject, void* slotNameFStr) {
    for (int i = 0; i < kMaxWritten; ++i)
        if (const Written w = g_written[i].load(std::memory_order_acquire))
            NotifyOneSEH(w, i, saveGameObject, slotNameFStr);
}

bool __fastcall SaveGameToSlotDetour(void* saveGameObject, void* slotNameFStr, int32_t userIndex) {
    const Verdict v = DecideSEH(saveGameObject, slotNameFStr);
    if (v == Verdict::Cancel) return false;
    const bool ok = g_saveGameToSlotTrampoline(saveGameObject, slotNameFStr, userIndex);
    if (ok && v == Verdict::Write) Notify(saveGameObject, slotNameFStr);
    return ok;
}

}  // namespace

bool Install() {
    if (g_done.load(std::memory_order_acquire)) return g_armed;

    // Gate the hook on saveSlot_C being loaded, so the world-vs-meta test is reliable from the
    // detour's very first fire. saveSlot_C loads with the save subsystem early; class_ready says when.
    if (!g_saveSlotGroup) {
        static const wchar_t* const kNames[] = {L"saveSlot_C"};
        g_saveSlotGroup = class_ready::Watch(kNames, 1, &OnSaveSlotReady, &OnSaveSlotGone, nullptr);
    }
    void* const saveSlotCls = g_saveSlotClass.load(std::memory_order_acquire);
    if (!saveSlotCls) return false;

    const uintptr_t addr = ue_wrap::FindPattern(prof::kSigSaveGameToSlot);
    ue_wrap::scan_ledger::Record(ue_wrap::scan_ledger::Scan::SaveGameToSlot, addr != 0);
    if (!addr) {
        // The signature is in the .exe image; a miss means it is stale for this build, and
        // retrying will not help.
        UE_LOGE("save_to_slot_hook: SaveGameToSlot signature not found -- NOT installed "
                "(sdk_profile.h::kSigSaveGameToSlot stale for this build?)");
        g_done.store(true, std::memory_order_release);
        return false;
    }

    // The class is published already (the callback above), so a save firing at the arming reads as a world save.
    ue_wrap::hook::Init();  // idempotent
    if (!ue_wrap::hook::Install(reinterpret_cast<void*>(addr),
                                reinterpret_cast<void*>(&SaveGameToSlotDetour),
                                reinterpret_cast<void**>(&g_saveGameToSlotTrampoline))) {
        UE_LOGE("save_to_slot_hook: MinHook install on SaveGameToSlot@%p FAILED",
                reinterpret_cast<void*>(addr));
        g_done.store(true, std::memory_order_release);
        return false;
    }

    g_armed = true;
    g_done.store(true, std::memory_order_release);
    UE_LOGI("save_to_slot_hook: INSTALLED (SaveGameToSlot@%p, saveSlot_C UClass=%p; save_main_C "
            "meta saves pass through)", reinterpret_cast<void*>(addr), saveSlotCls);
    return true;
}

void SetGate(Gate gate) { g_gate.store(gate, std::memory_order_release); }
bool AddWritten(Written written) {
    if (!written) return false;
    for (std::atomic<Written>& slot : g_written) {
        Written cur = slot.load(std::memory_order_acquire);
        if (cur == written) return true;
        if (!cur && slot.compare_exchange_strong(cur, written, std::memory_order_acq_rel)) return true;
    }
    // Every slot is taken: a subscriber that never hears a write. Said once, since a caller may retry.
    static std::atomic<bool> s_full{false};
    if (!s_full.exchange(true, std::memory_order_relaxed))
        UE_LOGE("save_to_slot_hook: the written-subscriber table is full (%d) -- a subscriber was refused and "
                "will never hear a world save", kMaxWritten);
    return false;
}

bool RemoveWritten(Written written) {
    if (!written) return false;
    for (std::atomic<Written>& slot : g_written) {
        Written cur = written;
        if (slot.compare_exchange_strong(cur, nullptr, std::memory_order_acq_rel)) return true;
    }
    return false;
}

}  // namespace ue_wrap::save_to_slot_hook
