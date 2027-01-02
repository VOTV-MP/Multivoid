// coop/player/player_profile_store.h -- where the HOST keeps each player's profile blob: the newest
// one in memory, and a copy on disk that is cut only when the host's world is saved.
//
// A profile and the world are two halves of one state: a disk profile newer than the saved world holds
// a pocketed item twice after a host restart, an older one loses what the player dropped. So a profile
// goes to disk as it stood when the saved world was GATHERED, and at no other moment; a host that quits
// without saving reverts world and profiles together (docs/players.md).
// MTA saves an account when it changed and 15 s have passed, and at quit (CAccountManager.cpp):
// its world is not persisted, so its accounts have nothing to stay consistent WITH; ours has.
// The file is coop_players/<save slot>/<guid>.json in the mod's folder; which save the live world stands in is
// coop/save/world_lineage's answer. The first read or cut of a loaded world makes sure of that slot's set
// (player_profile_sets::Resolve), and until that answers nothing is read or written. The blob is opaque here
// (coop/items/inventory_wire owns its layout), wrapped in a magic, an FNV hash, a nick and a last-seen time. A GUID that is
// not exactly 32 hex characters never becomes a path component.
// Game thread: the memory half has no lock.

#pragma once

#include "coop/player/player_profile_types.h"  // Found, Why, Storage, SetFiles

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace coop::player_profile_store {

// A nick as it may stand inside the file's JSON string field: UTF-8, capped, with the two JSON
// metacharacters dropped.
std::string NickForJson(const std::wstring& nick);

// What a Put did with a blob. Stored: `blob` is now the newest profile of the GUID. Same: it was byte-identical to the one held,
// which costs nothing at the next cut. Quarantined: the GUID is held back (HoldBack), so
// nothing of theirs is held.
// InvalidGuid: the GUID is not 32 hex characters.
enum class PutOutcome : uint8_t { Stored, Same, Quarantined, InvalidGuid };

// Keep `blob` as the newest profile of `guid` (taken by value: the caller moves its bytes in, or copies them first when a
// later reader of them needs them). Held for as long as the
// hosted world lives -- past the player's disconnect and past the last player's, so a rejoin gets what they left with and a
// save made after they left still cuts their last state. Loading another world (a new serial of coop/save/world_lineage)
// drops what is held: that world is as old as its save.
PutOutcome Put(const std::string& guid, std::vector<uint8_t> blob, const std::string& nickJson);

// A consumer of the store's world. Called on the game thread, once per lineage serial the store first sees, with that
// serial, from inside the store call that first reads it (Tick, SeeWorld, Put, Get, Quarantine, KeepOriginal, AnythingPending,
// MarkWorldGathered or CutToDisk), after the profiles and quarantines of the world before are dropped and the store counts
// the serial as its own. Two serials between two store calls announce once, with the newest; a mirror world announces
// nothing, and a late subscriber is told nothing of a world before it (it reads world_lineage::Observe().serial at its
// install). The list is called
// in registration order; a subscriber is added once at install and never removed, and a second Subscribe of the same
// function is a no-op. A subscriber only reads: it must not subscribe or unsubscribe inside a call, and must not call this
// store back. False only for a null function.
using WorldChangedFn = void (*)(uint32_t serial);
bool SubscribeWorldChanged(WorldChangedFn fn);

// Runs the store's world check and reads no file: a new world is announced to the subscribers from inside this call, so a
// consumer that keeps what it read asks it before it trusts that. Game thread.
void SeeWorld();

// The amender: a function that knows what a profile's items hold and rewrites a blob to the host's numbers. It is applied to a
// copy of the blob at each place bytes LEAVE the store, the cut to disk and Get, and nowhere else: a Put that completes after
// a leave-time amend would replace it with the client's own claim. The store never reads inside the blob. A GUID that is
// quarantined or not valid is never amended. The function returns whether it changed the blob. One amender at most; a second
// function is refused (false), the same one again is a no-op (true). Game thread.
using AmendFn = bool (*)(const std::string& guid, std::vector<uint8_t>& blob);
bool SetAmender(AmendFn fn);

// The newest profile of `guid`: the one held in memory, else the file (FNV-verified, falling back
// to the .bak of the last good file when the file is bad or gone). A corrupt file never yields unverified bytes. `outMoney`,
// when given, takes the host's count that goes beside it: this world's own (SetMoney), else the stored one; empty for none.
Found Get(const std::string& guid, std::vector<uint8_t>& outBlob, std::optional<std::string>* outMoney = nullptr);

// The host's count beside the profile of `guid` for the loaded world, a text with no quote or backslash (the file's "money"
// field). It travels with the blob: a change of it alone marks the profile changed, made from what is stored when nothing is
// held, so the next save writes it; the blob is never touched. `nickJson` goes with a profile made so.
void SetMoney(const std::string& guid, const std::string& money, const std::string& nickJson);

// This player's stored profile did not read, or was written by a build this one cannot parse.
// Its files are renamed to <name>.unread-<epoch seconds> beside the set, for recovery by hand, and the
// player starts a new profile that is kept as any other. A set-aside file remains in the folder it was found
// in: the set's copy to another slot and both removals of a set's files never copy it and never delete it.
// When a file cannot be renamed (another program holds it), both normally keep their names, and nothing of theirs is
// held or written for the rest of this hosted world: a starter kit streamed back must not overwrite what is
// there. Returns what the host is told of it, translated: a format whose %1$s is the player's name.
const char* Quarantine(const std::string& guid);

// Holds the GUID back until another world is hosted: nothing of theirs is held or written, Get answers HeldBack and their
// files stay as they are, also once they can be read, so no item comes out twice. The first reason stands. Returns what
// the host is told of it, translated: a format whose %1$s is the player's name. Quarantine of a held GUID answers the
// same.
const char* HoldBack(const std::string& guid, Why why);

// Keeps the stored profile of `guid`, as it stands, beside the one about to replace it, as <guid>.v3.json, or, when that
// name holds another profile or does not read, as <guid>.v3-<8 hex of the blob's hash>.json. A copy is never overwritten,
// never read back as a profile, moved aside only by ForgetSlot, and taken along when the set moves to another slot. A
// world with no file has none to keep: true. False when no copy holds it (said once per guid, or the loaded save's set is
// not reachable yet): nothing may replace the profile.
bool KeepOriginal(const std::string& guid);

// At a host session start: notes once (coop/mod_data/legacy_note) that a `coop_players` folder an
// older build left beside the exe is read by nothing now. The store's own first path comes only at
// a new-game ForgetSlot, a world save or a join, so the notice cannot wait for it. Any thread.
void NoteLegacyFolder();

// A save was just CREATED under `slot`. Its name was free, which the name of a deleted save is as
// well, and the profile files such a save left behind belong to no world: they are moved into a
// `<slot>.kept-<seconds>` folder and the folder is recorded empty, so a returning player is a first joiner of the new world
// and not the owner of items it never held. Returns how many files moved. When the folder can be neither marked nor cleared,
// this process neither reads nor writes the inventories under that name until a later new save of it clears it. Game thread.
size_t ForgetSlot(const std::wstring& slot);

// The game's save list copied the save `from` under the name `to`: what `from` is still owed is written first, its stored
// inventories are made sure of and brought beside the copy, as a save to another slot takes them (sets::Duplicate), and
// what has not landed is owed to the copy too. What a deleted save of the name `to` was owed ends. The live world's own
// names do not move. Game thread.
void DuplicateSlot(const std::wstring& from, const std::wstring& to);

// The folder the profiles of the world under `slot` stand in (what ForgetSlot empties), empty when the slot name or the mod's data
// folder does not resolve. For a drill that stands a stale file there. Any thread.
std::wstring ProfileDirOf(const std::wstring& slot);

// The sets a backup made while the save `slot` is hosted takes: that save's and its main save's, one without a file left
// out. False when a folder could not be read to its end. Any thread.
bool SetsForBackup(const std::wstring& slot, std::vector<SetFiles>& out);

// Is any profile held that a gather or a save would have to do something with?
bool AnythingPending();

// The game gathered the world into its save object: set aside every profile that changed since
// the last gather, as the copy the next save writes. Not always the moment of a save: during an
// event the game writes saves WITHOUT gathering (ue_wrap/engine/save_capture.h), and the world in
// such a file is the last gather's, so the profiles beside it must be too. Not closed: a profile
// reaches the host up to a second after the pickup it reports (the client's 1 Hz poll), so a save
// inside that second cuts a profile one pickup behind its world.
void MarkWorldGathered();

// The world was saved to `writtenSlot`: what the last gather set aside is owed to that name, as it stands now; then the set
// is brought beside the file if it stood under another slot, the folder's new state recorded, and what is owed written
// (atomically, through coop/atomic_file, keeping the previous file as .bak). Returns how many were written. One world is
// written under more than one name: a quicksave writes a new <main>_SUB_<n> file, and a plain save made after loading a
// subsave writes the main slot. So a cut to another slot first makes that slot's directory a copy of the set -- every
// player's file, held or not, with what it held of another state moved aside -- and the set stands there from then on. A
// step that fails leaves that directory marked as not a set; a save made while the loaded set is not reachable leaves only
// that mark. What does not land keeps these bytes whatever a later gather holds, and Tick tries it again, under that name's
// slot lock once the live world is elsewhere. It ends written, or when a new save takes the name, another world is saved
// over it, this world is saved back to it after another name, or another game holds it. Get gives back what is owed to the
// live world's slot.
size_t CutToDisk(const std::wstring& writtenSlot);

// Once a tick on the game thread: see a new world, make sure of its set, and every 2 s try again what did not reach a saved
// file. Costs one comparison once the set stands and nothing is owed.
void Tick();

// Tries now what did not reach a saved file: at a session's stop and at the process's orderly end. Game thread.
void Flush();

// What the host has to be told of storing, each once.
Storage TakeStorageNews();

// The loaded save's set was taken from another save and the host has not been told. TakeAdoptionNews gives that save's name
// once and records that it was told.
bool HasAdoptionNews();
bool TakeAdoptionNews(std::wstring& from);

// Boot selftest: a set meeting a save name again, on scratch folders of made-up files in the mod's data
// folder.
bool RunSetSelftest();

namespace dev {
// [dev] A drill's instrument: the bytes of `id`'s FILE in the loaded world's set (not its .bak, not what is held), false
// while none reads. `setStands`, when given, is whether the set's record (set.txt) stands beside it. Game thread.
bool ReadFile(const std::string& id, std::vector<uint8_t>& out, bool* setStands);
// [dev] Drops what is held of `id`, so the next Get reads the file; false, and nothing dropped, while bytes of it have
// still to be written. Game thread.
bool DropHeld(const std::string& id);
// [dev] While on, Get of kPaidAwardsId answers Busy. Game thread.
void HoldRecordBusy(bool on);
}  // namespace dev

}  // namespace coop::player_profile_store
