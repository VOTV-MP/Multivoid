// coop/save/slot_lock.cpp -- see coop/save/slot_lock.h.

#include "coop/save/slot_lock.h"

#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <mutex>

namespace coop::slot_lock {

namespace {

// A kernel object's name is at most MAX_PATH, and a save's name may be as long as a file's.
constexpr size_t kNameCap = 200;

std::mutex g_hostedMu;
std::wstring g_hosted;  // under g_hostedMu

}  // namespace

bool SlotLock::Acquire(const std::wstring& scope, const std::wstring& slot, uint32_t waitMs) {
    Release();
    // The file system takes two cases of one save name for one file, so the mutex does too.
    std::wstring name = scope + slot;
    ::CharLowerBuffW(name.data(), static_cast<DWORD>(name.size()));
    if (name.size() > kNameCap) name = name.substr(0, kNameCap) + std::to_wstring(name.size());
    HANDLE mutex = ::CreateMutexW(nullptr, FALSE, (L"Local\\multivoid-slot-" + name).c_str());
    if (!mutex) {
        UE_LOGW("slot_lock: the lock of a save slot cannot be made (Win32 %lu)", ::GetLastError());
        return false;
    }
    const DWORD got = ::WaitForSingleObject(mutex, waitMs);
    if (got != WAIT_OBJECT_0 && got != WAIT_ABANDONED) {
        ::CloseHandle(mutex);
        return false;
    }
    mutex_ = mutex;
    return true;
}

void SlotLock::Release() {
    if (!mutex_) return;
    ::ReleaseMutex(mutex_);
    ::CloseHandle(mutex_);
    mutex_ = nullptr;
}

void NameHostedSlot(const std::wstring& slot) {
    std::lock_guard<std::mutex> hold(g_hostedMu);
    g_hosted = slot;
}

std::wstring HostedSlot() {
    std::lock_guard<std::mutex> hold(g_hostedMu);
    return g_hosted;
}

}  // namespace coop::slot_lock
