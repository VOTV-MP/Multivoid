// coop/player_data/slot_lock.h -- one named mutex per save slot name, shared by the games on this PC.
// The pass holds it while it moves that slot's files and a host holds it while it hosts that slot. The
// thread that got it owns it: release on the same thread. A holder that died counts as got.

#pragma once

#include <cstdint>
#include <string>

namespace coop::player_data {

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
};

}  // namespace coop::player_data
