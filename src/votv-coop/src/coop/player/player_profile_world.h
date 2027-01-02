// coop/player/player_profile_world.h -- what the store knows of the world it keeps, and what a save of it still owes its
// file: where the world's set stands, which folders it brought or cut, who is held back in it, the order a counted save
// goes in, and the retries. On a folder and a world the caller names, so the boot selftest runs it on scratch ones.
// Defined in player_profile_world.cpp.
//
// Co-located with the units that use it: the store and its selftest.

#pragma once

#include "coop/player/player_profile_types.h"  // Found, Why, and Storage, what the host is told
#include "player_profile_owed.h"  // co-located: what a save froze that did not reach its file
#include "player_profile_sets.h"  // co-located: the folders the sets stand in

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::player_profile_store::world {

// One profile as a save takes it: set aside at the gather, its bytes as they leave the store.
struct Frozen {
    std::string guid;
    std::vector<uint8_t> blob;
    std::string nick;
    std::optional<std::string> money{};  // the host's count beside them
};

// Every call names the folders it works on (`at`, with the game's save folder for the calls that may take a set from
// another save). What is owed outlives the world it was frozen in: it is its file's.
class World {
public:
    // `lockScope`: a selftest's own names for the slot locks, "" for the games' own.
    explicit World(std::wstring lockScope = {}) : lockScope_(std::move(lockScope)) {}

    // Another world was loaded, from the slot `loaded` ("" for one with no file yet).
    void Enter(uint32_t serial, const std::wstring& loaded);

    uint32_t Serial() const { return serial_; }
    const std::wstring& SetSlot() const { return setSlot_; }
    bool Resolved() const { return resolved_; }

    // Whether the loaded slot's set is made sure of (sets::Resolve), tried the first time it is asked for and then when
    // the retry is due, or at once when `now`. False: nothing is read or written for this world yet.
    bool Ready(const sets::Slots& at, bool now);

    // The bytes owed for `guid` to the slot this world was loaded from or last written to, null for none; and their count.
    const std::vector<uint8_t>* Owed(const std::string& guid) const { return owed_.Find(last_, guid); }
    const std::optional<std::string>* OwedMoney(const std::string& guid) const { return owed_.FindMoney(last_, guid); }

    // The players held back in this world: nothing of theirs is read, held or written until another is loaded. The first
    // reason stands; `second` is true for the call that made it.
    std::pair<Why, bool> HoldBack(const std::string& guid, Why why);
    std::optional<Why> HeldBack(const std::string& guid) const;

    // The newest profile of `guid` as the store's Get answers, before the host's numbers go in: held back; else the copy
    // held in memory (`held`, null for none); else, in a world of this process's own, the owed bytes, else the file. `money`
    // takes the count that stands beside owed bytes or a file, empty for none and for a held copy.
    Found Get(const sets::Slots& at, bool ours, const std::string& guid, const std::vector<uint8_t>* held,
              std::vector<uint8_t>& out, std::optional<std::string>* money = nullptr);

    // <the set's folder>/<guid>.json, empty while a piece is missing.
    std::filesystem::path FilePath(const sets::Slots& at, const std::string& guid) const;

    // A counted save wrote the world to `written` with these profiles. Returns how many were written beside it.
    size_t Cut(const sets::Slots& at, const std::wstring& written, std::vector<Frozen> cuts);

    // Something did not reach a saved file.
    bool Pending() const { return !owed_.Empty() || followOwed_; }

    // Whether Tick has anything to do now. It looks at no folder.
    bool Due(bool ours) const;

    // `ours`: the live world is this process's own, not a mirror of another's.
    void Tick(const sets::Slots& at, bool ours);

    // One try at what did not reach a saved file: the live world's follow, then what is owed.
    void Retry(const sets::Slots& at, bool ours);

    // A new save took the name. Returns the files moved aside.
    size_t Forget(const sets::Slots& at, const std::wstring& slot);

    // The game copied the save `from` under the name `to`: what the source is owed is written first, the set is brought
    // beside the copy, and what still has not landed is owed to the copy too.
    void Duplicate(const sets::Slots& at, const std::wstring& from, const std::wstring& to, bool ours);

    Storage TakeStorageNews();

    bool HasAdoptionNews() const { return !news_.empty(); }
    bool TakeAdoptionNews(const sets::Slots& at, std::wstring& from);

private:
    bool Follow(const sets::Slots& at, const std::wstring& written);
    // The set of `source` did not reach `written`: the folder says so, or the saying of it is owed.
    void Mark(const sets::Slots& at, const std::wstring& source, const std::wstring& written);
    // The folder of `written` says `line`, of the set in `source`, or the saying of it is owed.
    void Say(const sets::Slots& at, const std::wstring& written, record::Record line, const std::wstring& source);
    // The name holds another save's folder from here on: nothing is brought from it, and no follow goes to it. Called
    // while the folder still holds what it held.
    void Release(const sets::Slots& at, const std::wstring& slot);
    void Settle();
    // The record id this world left in the folder of `slot`, "" for none; whether the folder still has it; taking the id
    // it has now as this world's own; and forgetting it.
    std::string CutOf(const std::wstring& slot) const;
    bool Vouches(const sets::Slots& at, const std::wstring& slot) const;
    void Vouch(const sets::Slots& at, const std::wstring& slot);
    void DropMine(const std::wstring& slot);

    const std::wstring lockScope_;

    // Of the world entered last.
    uint32_t serial_ = 0;       // the lineage's serial of this world
    std::wstring loaded_;       // the slot it was loaded from, "" for a world with no file yet
    std::wstring last_;         // the slot it was loaded from, then the one it was last written to
    std::wstring setSlot_;      // where its whole set stands: the loaded slot, then each save's that the set reached;
                                // "" also once another save took that name
    bool resolved_ = false;     // the loaded slot's set has been made sure of; nothing is read or written before
    bool tried_ = false;
    bool followOwed_ = false;   // the set did not reach the file last written
    bool followHasSet_ = false; // and there are stored profiles that did not go with it
    std::chrono::steady_clock::time_point nextTry_{};
    // The folders this world brought or cut, each with the record id it left there. While a folder has that id its
    // namesakes are this world's own to replace.
    struct Mine {
        std::wstring slot;
        std::string cut;
    };
    std::vector<Mine> mine_;
    std::wstring news_;               // the save the set was taken from, not yet told to the host
    std::unordered_map<std::string, Why> heldBack_;  // never written over

    // What a counted save froze that has not reached its file.
    owed::Book owed_;
    std::chrono::steady_clock::time_point nextOwedTry_{};

    // Storing as the host is told of it: a run of failures, whether it lost anything, and the line not yet taken.
    bool failing_ = false;
    bool lost_ = false;
    Storage storage_ = Storage::Quiet;
};

}  // namespace coop::player_profile_store::world
