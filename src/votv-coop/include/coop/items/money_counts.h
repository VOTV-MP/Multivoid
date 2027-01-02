// coop/items/money_counts.h -- how many money items the host counts for each player, by item name (`pmoney_*`).
//
// A guest's money items stay in its own game's bag and hand. The host keeps its own count per player GUID and per name: what its
// own records and actors saw the player take adds to it, and what the player gives up through the host (an ATM, a vending
// machine, a drop, a put into a container) is taken from it. What is not in the count does not pay and does not enter the host's
// world. Keys play no part: a name is a denomination, and one unit of a name is as good as another.
//
// Precedent: Source's server owns the count (basecombatcharacter.cpp:3000), and MTA's server owns what it gave.
//
// The count stands beside the player's stored profile (player_profile_store::SetMoney), so a restart of the host reads the
// host's number. Residual: a profile file from a build before the count, or one restored by hand, counts what it says once.
//
// Lifetime: a count is kept across a player's leave and the session's end, and ends at the world's change. A unit agreed to an
// ATM is reserved until the ATM says what became of the bill; a leave and a session's end give it back.
//
// Host, game thread, no tick. Off the host, for the host's own seat and for a seat with no GUID a call does nothing and a
// question answers that nothing is refused. A player the host's rule lets use the spawn menu or the cheat tools is not refused
// a way that rule opens (a drop, a dropped container's contents, a put); its count goes down to zero and no further.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace coop::net {
class Session;
}  // namespace coop::net
namespace ue_wrap::save_record { struct SaveRecord; }

namespace coop::money_counts {

// A money item's name, whatever its case.
bool IsMoneyName(const std::wstring& name);

// ---- what came in ----

// One money item came into `slot`'s keeping, by `way` (words for the log). Another name adds nothing.
void Add(uint8_t slot, const std::wstring& name, const char* way);
// Every money item `record` is and carries.
void AddRecord(uint8_t slot, const ue_wrap::save_record::SaveRecord& record, const char* way);
// A committed take from a container: the host's record of the item, what lies inside it read from the host's own slots.
void AddFromContainerTake(uint8_t slot, const ue_wrap::save_record::SaveRecord& record);
// The money items the live prop `key` names in the host's world is and holds, none for no such prop: read before a guest's
// key-only destroy ends it.
std::vector<std::wstring> MoneyUnderKey(const std::wstring& key);

// The count `guid`'s player (`slot`) starts from, once per GUID and hosted world, asked where the joiner is handed its
// profile: the count stored beside it (`stored`) when there is one, else the money records of the stored profile `blob`; an
// empty count with no stored profile (`blob` null). A rejoin in the same world starts nothing again.
void SeedFromProfile(uint8_t slot, const std::string& guid, const std::optional<std::string>& stored,
                     const std::vector<uint8_t>* blob);

// ---- what goes out ----

// Asked before a way the host's cheat rule opens: true, and said once for this ask, when the player has no free unit.
bool Refuses(uint8_t slot, const std::wstring& name, const char* way);
// The same question of a way that rule does not open (a vending machine's coin).
bool Holds(uint8_t slot, const std::wstring& name, const char* way);
// The item went: one free unit off, never below zero.
void Spend(uint8_t slot, const std::wstring& name, const char* way);
// The question and the spend in one, for a way the cheat rule opens.
bool TrySpend(uint8_t slot, const std::wstring& name, const char* way);

// A guest announces a prop it holds (coop/props/trash_collect_sync). Pass: no money item, or one the host has under `key`.
// New: a money item that will be born here, which the count holds. Refused: it must not be born (none counted, or no key).
enum class Announced : uint8_t { Pass, New, Refused };
Announced JudgeAnnounced(uint8_t slot, const std::wstring& key, const std::wstring& name);
// After a New one was applied: its unit leaves the count if the prop was born.
void SpendAnnounced(uint8_t slot, const std::wstring& key, const std::wstring& name);

// What follows a dropped container into the world: the money records past what the host counts for the player are taken out
// of `records`, nested ones included, and how many were. Nothing is spent here. A player the cheat rule lets keeps them all.
size_t TakeOutUncounted(uint8_t slot, std::vector<ue_wrap::save_record::SaveRecord>& records, const char* way);
// The money records of the first `n` of `records`, nested ones included, went into the world.
void SpendRecords(uint8_t slot, const std::vector<ue_wrap::save_record::SaveRecord>& records, size_t n, const char* way);

// ---- the reserved unit (one per player) ----

// Holds one free unit back for an agreed payment. False, and said, when the player has none or one is reserved already.
bool Reserve(uint8_t slot, const std::wstring& name, const char* way);
// The reserved unit is gone (paid, or lost with its bill).
void PayReserved(uint8_t slot, const char* why);
// The reserved unit is the player's again.
void ReturnReserved(uint8_t slot, const char* why);

// ---- the session ----

void Install(coop::net::Session* session);
// A player left: its reserved unit is given back; its count stays for the world.
void OnPeerLeft(uint8_t slot);
// The session ended: every reserved unit is given back.
void OnDisconnect();

// Boot selftest of the count's table: in, out, the reserved unit's every exit, what a record carries, the floor, the cap on
// names and the count's text both ways.
void RunSelftest();

namespace dev {
// [dev] The red arm `money_counts_red` is `token`.
bool Red(const char* token);
// [dev] A drill's reads on the host: how many of `name` the count holds for the slot's player, how many refusals it has said
// and how many key-only destroys of a guest it was asked to name (a prop placed and taken back).
uint32_t Count(uint8_t slot, const std::wstring& name);
uint32_t Refusals();
uint32_t KeyOnlyTakes();
// [dev] Told by the seam of each key-only destroy it was asked about.
void NoteKeyOnlyTake();
}  // namespace dev

}  // namespace coop::money_counts
