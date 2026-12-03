// coop/items/item_contents_internal.h -- the store the ledger's two halves share: item_contents.cpp (the entries, the spends, the
// held pour, the holder's side) and item_contents_seams.cpp (the host's seams that seed it, the drop and the record gate).
//
// Co-located private header of coop/items/item_contents: not an API. Game thread, host.

#pragma once

#include "item_contents_classes.h"

#include "coop/items/item_contents.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_set>

namespace coop::item_contents::detail {

// One entry: an item a player owns, its number and where it came from. A dropped entry waits for the drop's record until
// `releaseAtMs` (the drop lane's awaited-record deadline), and ends at the record's answer or then.
struct Entry {
    float value = 0.f;
    Source source = Source::Claimed;
    const ClassRow* row = nullptr;
    bool corrected = false;        // the holder was told this number (the world-ready edge tells it again)
    bool dropped = false;
    uint64_t releaseAtMs = 0;
};

enum class Add : uint8_t { Added, Exists, Capped, Foreign };

// The entry of (guid, key), or null; a dropped entry past its deadline is gone.
Entry* Lookup(const std::string& guid, const std::wstring& key);
// The entry of `key` under any GUID, and whose it is (null owner when none).
Entry* LookupAny(const std::wstring& key, const std::string** owner = nullptr);
// Precedence of a key's number, one rule: a TAKE the host observes (Place: a judged take, a container's take, the host's own copy)
// always overrides a tombstone or a CLAIMED entry; a CLAIM (Insert: a profile's record) never overrides a tombstone or an OBSERVED
// entry, and seeds from the tombstone's number when there is one.
// A new entry; an existing one is never overwritten. Foreign: the key is another GUID's. Capped: the GUID holds the most.
Add Insert(const std::string& guid, const std::wstring& key, const ClassRow& row, float value, Source source);
// The entry of `key` is the GUID's, whatever stood under the key before, an OBSERVED entry or another GUID's included: a take is
// the host's own copy of the item. False, with nothing erased, when the GUID is at its cap.
bool Place(const std::string& guid, const std::wstring& key, const ClassRow& row, float value);
void Release(const std::string& guid, const std::wstring& key);
// The drop of `key` was answered (its record judged, or its deadline passed): the entry ends but its number stays as a
// tombstone, so a claim of the key that follows (the owner pockets the item again) is counted from it, never from the claim.
void EndDrop(const std::string& guid, const std::wstring& key);
void KeepAsTomb(const std::string& guid, const std::wstring& key, float value, Source source);
// A take the host observed seeded `key` for `slot`: its held pour is judged first, then the holder is sent ONE number, the entry's
// after that pour, so its copy shows what the host counts and not the number before the pour.
void SeedSettled(uint8_t slot, const std::wstring& key);
// Whether the GUID holds a live entry.
bool HasEntries(const std::string& guid);
// The GUID's entries whose key is not in `present` (the keys of the profile that arrived) and is not `heldKey`, a dropped one
// apart, become tombstones: each keeps its number and leaves the live cap, and a later claim of the key is counted from it.
// Tombstones are capped per GUID and in all (kMaxTombstonesPerGuid, kMaxTombstones; the oldest goes, said once); a take the host
// observes ends the key's tombstone. A destroy does not: it cannot tell an item consumed from one taken into an inventory, and the
// per-GUID quota is what bounds the growth.
void TombstoneAbsent(const std::string& guid, const std::unordered_set<std::wstring>& present, const std::wstring& heldKey);
inline constexpr size_t kMaxTombstonesPerGuid = 256;   // one GUID evicts its own oldest first
inline constexpr size_t kMaxTombstones = 4096;         // the pool's backstop, its oldest going first
// Every entry and tombstone goes (the store's world changed).
void ClearAll();
// True the first time per slot that the host's row could not be sent back to it (said once; a leave resets it).
bool FirstRowRefusal(uint8_t slot);

// The GUID of a client slot; empty when none is known.
const std::string& GuidOf(uint8_t slot);
bool IsHost();
coop::net::Session* SessionNow();

// The ItemContentState to `slot`: set (the key's number), or restore (give back to the item in the hand).
void SendSet(uint8_t slot, const std::wstring& key, float value);
void SendRestore(uint8_t slot, float amount);

// A seed or a hand key event reached `slot`: its held pour is judged again.
void DrainPour(uint8_t slot);
// The profile of `slot` is one the ledger seeds nothing from (quarantined or invalid), or is not.
void SetUnseedable(uint8_t slot, bool unseedable);

coop::item_contents::dev::Counts& MutableCounts();
// [dev] The drill's red arm named `token` is set (config item_contents_red, never set in play). Read once.
bool Red(const char* token);
inline constexpr uint64_t kDropAnswerMs = 15000;   // the drop lane's awaited-record deadline (prop_record_awaits)

// The seams' own installs and teardown, called from item_contents.cpp's.
void InstallSeams(coop::net::Session* session);
void OnWorldChanged(uint32_t serial);

}  // namespace coop::item_contents::detail
