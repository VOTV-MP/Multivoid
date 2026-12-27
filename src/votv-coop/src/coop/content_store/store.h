// coop/content_store/store.h -- one store: the thread, its queue and the index under one mutex. The game has one, behind
// content_store.h's functions; the selftest runs its own on a scratch folder. Each member is content_store.h's of the same
// name. Private to coop/content_store.

#pragma once

#include "coop/content_store/store_types.h"

#include <filesystem>
#include <memory>
#include <vector>

namespace coop::content_store {

// The most bytes of writes waiting or in hand, and the free space under which nothing is written.
inline constexpr uint64_t kWaitingMax = 32ull << 20;
inline constexpr uint64_t kDriveFloor = 2ull << 30;

class Store {
public:
    // A store that says nothing is the selftest's. `waitingMax`: the most bytes of writes waiting or in hand.
    explicit Store(bool says, uint64_t waitingMax = kWaitingMax);
    ~Store();   // Stop(): the thread ends by itself
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;

    void Start(const std::filesystem::path& modData, std::optional<uint64_t> bytes, HashFn hash);
    void SetBound(std::optional<uint64_t> bytes);
    bool Ready() const;
    bool Has(const Id& id, uint32_t bytes) const;
    void Read(uint64_t ticket, const Id& id, uint32_t bytes, CheckFn check);
    bool TakeDone(Done& out);
    void Keep(const Id& id, std::vector<uint8_t> bytes);
    void Clear();
    void Empty(const std::filesystem::path& modData, void (*emptied)());
    void AlsoEmpty(bool (*also)(const std::wstring& modData));
    Now Current() const;
    uint32_t Revision() const;
    void Stop();
    std::filesystem::path KeptFile(const Id& id) const;
    void DevBlind(bool on);
    void DevSkipHash(bool on);

    // The selftest's: returns when no job waits or runs.
    void Settle();

private:
    class Shared;   // what the thread holds on to
    std::shared_ptr<Shared> s_;
};

}  // namespace coop::content_store
