// coop/save/slot_lock.h -- one named mutex per save slot name, shared by the games on this PC, and the
// name of the save a host start is made for. A host holds its save's lock while it hosts, so two games of
// one mod folder cannot host one save. The thread that got a lock owns it: release on the same thread. A
// holder that died counts as got.

#pragma once

#include <cstdint>
#include <string>

namespace coop::slot_lock {

class SlotLock {
public:
    SlotLock() = default;
    ~SlotLock() { Release(); }
    SlotLock(const SlotLock&) = delete;
    SlotLock& operator=(const SlotLock&) = delete;

    // Releases what is held, then takes `slot`'s mutex, waiting `waitMs` at most. `scope` keeps a
    // selftest's names apart from the games' own, which pass none. False: another thread or game has it,
    // or it cannot be made.
    bool Acquire(const std::wstring& scope, const std::wstring& slot, uint32_t waitMs);

    void Release();

private:
    void* mutex_ = nullptr;
    std::wstring name_;  // the mutex's name, while it is held
};

// Whether a lock of this process holds `slot`'s mutex, on any thread. Any thread.
bool HeldHere(const std::wstring& scope, const std::wstring& slot);

// The name of `slot`'s mutex, for a selftest that holds it as another game would.
std::wstring MutexName(const std::wstring& scope, const std::wstring& slot);

// The slot of the save a host start is made for, empty for a New Game with no file yet. Named on the
// game thread when the start is made, read by the thread that starts the session.
void NameHostedSlot(const std::wstring& slot);
std::wstring HostedSlot();

}  // namespace coop::slot_lock
