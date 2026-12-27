// coop/content_store/content_store.cpp -- the game's one store (store.h), behind content_store.h's functions.

#include "coop/content_store/content_store.h"

#include "store.h"

#include <utility>

namespace coop::content_store {

namespace {

// Made once and never destroyed: its thread may still be at work when the process ends.
Store& Game() {
    static Store* const store = new Store(true);
    return *store;
}

}  // namespace

void Start(const std::filesystem::path& modData, std::optional<uint64_t> bytes, HashFn hash) {
    Game().Start(modData, bytes, hash);
}
void SetBound(std::optional<uint64_t> bytes) { Game().SetBound(bytes); }
bool Ready() { return Game().Ready(); }
bool Has(const Id& id, uint32_t bytes) { return Game().Has(id, bytes); }
void Read(uint64_t ticket, const Id& id, uint32_t bytes, CheckFn check) { Game().Read(ticket, id, bytes, std::move(check)); }
bool TakeDone(Done& out) { return Game().TakeDone(out); }
void Keep(const Id& id, std::vector<uint8_t> bytes) { Game().Keep(id, std::move(bytes)); }
void Clear() { Game().Clear(); }
void Empty(const std::filesystem::path& modData, void (*emptied)()) { Game().Empty(modData, emptied); }
void AlsoEmpty(bool (*also)(const std::wstring& modData)) { Game().AlsoEmpty(also); }
Now Current() { return Game().Current(); }
uint32_t Revision() { return Game().Revision(); }
void Stop() { Game().Stop(); }
std::filesystem::path KeptFile(const Id& id) { return Game().KeptFile(id); }
void DevBlind(bool on) { Game().DevBlind(on); }
void DevSkipHash(bool on) { Game().DevSkipHash(on); }

}  // namespace coop::content_store
