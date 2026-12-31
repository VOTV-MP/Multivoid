// coop/player/player_profile_owed.h -- the profiles a counted save froze that have not reached their file: per save
// name, the bytes as they stood at that save, written again until they land. On folders and locks the caller names, so
// the boot selftest runs it on scratch ones. Defined in player_profile_owed.cpp.
//
// Co-located with the units that use it: the store and its selftest.

#pragma once

#include "player_profile_sets.h"  // co-located: the folders the bytes go into

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::player_profile_store::owed {

// What the caller knows of this process at a retry.
struct Now {
    std::wstring live;       // the slot the live world was loaded from or last written to, "" for no live world of its own
    bool ready = false;      // that slot's folder holds the world's whole set
    std::wstring lockScope;  // a selftest's own lock names
};

// What a retry came to.
struct Retried {
    size_t written = 0;
    size_t ended = 0;  // given up: the name is hosted by another game, whose own bytes are newer
};

class Book {
public:
    // A counted save of the world `serial` froze these bytes for `slot`; they replace what was owed there for `guid`.
    void Freeze(const std::wstring& slot, uint32_t serial, const std::string& guid, std::vector<uint8_t> blob,
                std::string nick);

    // A save of the world `serial` goes to `slot`: what another world froze for the name ends. Returns how many ended.
    size_t Claim(const std::wstring& slot, uint32_t serial);

    // The world `serial` was loaded from `slot`, so what is owed there is that world's own.
    void Adopt(const std::wstring& slot, uint32_t serial);

    // A save went to `to` while bytes of the same world were owed for `from`: `to` gets its own copy of each it has no
    // newer bytes for, and `from` keeps its own.
    void Carry(const std::wstring& from, const std::wstring& to, uint32_t serial);

    // A new save took the name: what is owed for it ends. Returns how many.
    size_t Forget(const std::wstring& slot);

    // The bytes owed for `guid` under `slot`, null for none. Valid until the next call that changes the book.
    const std::vector<uint8_t>* Find(const std::wstring& slot, const std::string& guid) const;

    bool Empty() const { return slots_.empty(); }
    bool Owes(const std::wstring& slot) const;

    // Writes what is owed for `slot` into its folder, under a new record id. What is not written stays.
    size_t Drain(const sets::Slots& at, const std::wstring& slot);

    // One try at everything owed: the live world's slot when its set stands there; any other under that name's lock,
    // once its folder is a whole set.
    Retried Retry(const sets::Slots& at, const Now& now);

private:
    struct Entry {
        std::string guid;
        std::vector<uint8_t> blob;
        std::string nick;
        uint32_t serial = 0;
        uint64_t order = 0;  // which of two is newer
    };
    struct Slot {
        std::wstring name;
        std::vector<Entry> entries;  // never empty
    };

    Slot* At(const std::wstring& slot);
    const Slot* At(const std::wstring& slot) const;
    void Set(const std::wstring& slot, Entry entry);
    void Prune();

    std::vector<Slot> slots_;
    uint64_t order_ = 0;
};

}  // namespace coop::player_profile_store::owed
