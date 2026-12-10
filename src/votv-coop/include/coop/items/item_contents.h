// coop/items/item_contents.h -- what the host counts of the items a player owns, by the item's key.
//
// A held or carried item's contents (a gas can's fuel, a cement bag's units, a concrete bucket's units) belong to its holder's
// own game, and the host reads none of them: a client's pour reports the fuel its own can gave, and a client's profile says
// what its can holds. This ledger is the host's own count, per player GUID and per item key (a prop's `key`, which survives the
// item's put-away and take-out, where its class and name tell two cans apart no better than any other can). The count starts
// where the host saw the item's number (a judged take of a world prop, a take from a container the host holds the record of:
// OBSERVED) or, for an item the host never saw, from the holder's own profile, bounded by the class maximum (CLAIMED); a
// CLAIMED entry is replaced by the host's own number the first time a take is observed, and a key that is live in the host's
// world or owned by another GUID seeds nothing; a drop of a key another GUID owns is refused before the birth. A spend is paid
// from the entry, so what the host's own target takes (fuel in a generator) is never more than the item held; a drop writes the
// entry into the host's copy of the prop and the entry ends at the record's answer. The holder is told the host's number
// (ItemContentState) when a spend paid less than it reported, when a seed bounded a claim, at a take the host observed and at its world-ready edge; the
// profile the store holds is rewritten to the host's numbers where its bytes leave the store (player_profile_store::SetAmender).

#pragma once

// Residual, said: an item the host never saw (a craft, a buy, a reward, a profile's own item) is the holder's claim up to its
// class maximum, since the host cannot know better; once it is an entry, it is the host's. At a join the host's own bytes come
// first: the profile the store holds, amended, is what the joiner is handed, and its absent keys seed from those bytes as
// OBSERVED (SeedFromStoredProfile), so the joiner's later blobs find entries; only a GUID the store never held seeds from
// the client's own claim.

// Divergence from MTA, and the precedent followed instead. MTA takes the client's reported ammo once the weapon matches
// (CPlayerPuresyncPacket.cpp:268-272; slot-indexed, CPed.cpp:349-356). Source's server owns the count (basecombatcharacter.cpp:3000
// clamps the ammo given; basecombatweapon_shared.cpp:2336 takes the shots from the clip). We follow Source's shape, since the
// contents are spent on world targets the host owns (fuel into its generator), and a claim taken as sent would be a gift to
// every one of them.

// Lifetime: an entry is kept per GUID across a leave and the end of a session (the stored profile persists, and a rejoin must
// find the entries), and ends at a world change, at its item's drop or when a take the host observes replaces it. An entry
// whose key is absent from its GUID's arriving profile becomes a tombstone (its number kept, off the live cap, at most 256 per GUID, its oldest going first), so
// a key that comes back is counted from it. A session's end clears the counters and drops the held pours unanswered.
// Host: game thread, no tick work beyond Tick's one test. The client half is OnState alone.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::net {
class Session;
struct ItemContentStatePayload;
}  // namespace coop::net
namespace ue_wrap::save_record { struct SaveRecord; }

namespace coop::item_contents {

// Where an entry's number came from: the host saw it (OBSERVED), or the holder's profile said it (CLAIMED).
enum class Source : uint8_t { Observed, Claimed };

// The most entries one GUID keeps; a seed past it is refused and logged.
inline constexpr size_t kMaxEntriesPerGuid = 256;

// ---- the ledger ----

// The entry's number. False when `guid` holds no entry under `key`.
bool Peek(const std::string& guid, const std::wstring& key, float& value);
// An existing entry set to `value`, held to the class maximum. False when there is none.
bool Set(const std::string& guid, const std::wstring& key, float value);
// A live entry of `key` (any GUID) takes `value`, and so does a tombstone of it; nothing when there is neither. A host-side writer of a counted prop's content
// (the cremator's fill) calls it so a pending drop's record is judged against the new number. Game thread.
void NoteHostWrite(const std::wstring& key, float value);
// `need` taken from the entry whole, or none of it: false when the entry holds less.
bool SpendAll(const std::string& guid, const std::wstring& key, float need);
// Up to `want` taken from the entry: what was paid (zero when there is no entry).
float SpendUpTo(const std::string& guid, const std::wstring& key, float want);
// The drop-intent judge's question, counted: whether `slot`'s drop of `key` is refused because the key is an entry another GUID
// owns (a forged or colliding key). Said once per slot.
bool RefusesDrop(uint8_t slot, const std::wstring& key);

// The key of the item `slot` holds, when the host observed it (hand_record_sync) AND the ledger holds an entry for it under that
// slot's GUID whose class is the held class's; empty otherwise. Never a key seeded from the hand record alone.
std::wstring HeldKey(uint8_t slot);

// The ledger of the item `slot` holds: Peek, Set, SpendAll and SpendUpTo on (that slot's GUID, HeldKey(slot)). False (zero paid)
// when the hold has no entry.
bool PeekHeld(uint8_t slot, float& value);
bool SetHeld(uint8_t slot, float value);
bool SpendAllHeld(uint8_t slot, float need);
bool SpendUpToHeld(uint8_t slot, float want, float reported, float& paid);
// [dev] The drill's red `trust` is set: the fuel judges pay what the client reported, as before the count. Read once.
bool ReportsTrusted();

// The held cement bag's or concrete bucket's number, which starts from the class default (said once per slot) when the hold has
// no entry but the host observed its key. False with no observed key at all.
bool PeekHeldOrDefault(uint8_t slot, const wchar_t* cls, float& value);

// A write that did not land is undone: the held entry set back to `before` and its holder sent the host's number.
void RestoreHeld(uint8_t slot, float before);

// ---- a pour the host holds for a count that has not arrived ----

// A pour on a held item whose key has no entry yet is held, one per slot, until a seed or the hand record's key arrives (event),
// or Tick's five-second bound. `fn` re-judges it (Retry) or answers it (Refuse); a Refuse has already sent the holder a RESTORE
// of `amount`, so the can it poured from gets it back.
struct PourAsk {
    std::wstring target;     // the machine's key
    float amount = 0.f;      // what the client's copy poured
    uint32_t reqId = 0;      // the request's id, for a judge that answers by id
    uint64_t sinceMs = 0;    // when it was first held (zero: now)
};
enum class Resume : uint8_t { Retry, Refuse };
using ResumeFn = void (*)(uint8_t slot, const PourAsk& ask, Resume why);
// A verb on the held item (the bag's transfer, the mix) whose key the host has not observed yet waits in the same window as a held
// pour, one per slot, five seconds from the first wait of either. Ready: the hold has an observed key (or the slot's profile seeds
// nothing, and the verb is judged on what it reads). Waiting: the window is open, the request stays queued. Expired: the bound
// passed, the verb is refused; its next ask opens a window of its own.
enum class KeyWait : uint8_t { Ready, Waiting, Expired };
KeyWait WaitForHeldKey(uint8_t slot);
// Held, or refused at once when the slot's profile is one the ledger seeds nothing from (said once per slot).
void HoldPour(uint8_t slot, const PourAsk& ask, ResumeFn fn);

// ---- seeds and events (host) ----

// The hand record's key for `slot` was set or cleared (hand_record_sync): a held pour is re-judged on a set and refused on a clear.
void OnHeldKeyChanged(uint8_t slot);
// A take from a container the host holds the record of committed: the record's item is `slot`'s, OBSERVED.
void SeedFromContainerTake(uint8_t slot, const ue_wrap::save_record::SaveRecord& record);
// The host hands `guid`'s joiner (`slot`) the profile its store holds, amended: each counted record of those bytes whose key has
// no entry seeds from them as OBSERVED, the host's own bytes being what the joiner will hold.
void SeedFromStoredProfile(uint8_t slot, const std::string& guid, const std::vector<uint8_t>& blob);

// Subscribe the host's seams (judged destroy, accepted birth, received profile), the profile store's amender and its world
// change, and the drop gate. Every Subscribe's refusal is logged.
// Two paths hold a counted prop's content to the host's number. In every record a client sends the content field is the host's (a field
// claim: the host keeps its own number, applies the rest and sends the sender its row), descendants of the class included. The
// record the host awaits from a dropper is the whole state of the dropped prop and is exempt from that keep, so the drop gate
// refuses it whole when its number differs from the entry's (a lower one too: a drop that crossed a host fill never lowers it).
// Residual, said: a client's local spend into a target with no host lane (a lamp, a torch) is given back to its can at the
// drop (tracked: the lamp's fuel lane).
void Install(coop::net::Session* session);
// The world-ready edge of `slot`: the keys the host corrected for it, again.
void SendJoinSnapshotForSlot(int slot);
// A peer left: its held pour is dropped (its sender is gone, nothing to answer), its transient state goes; its entries stay for
// the world (a rejoin finds them).
void OnPeerLeft(uint8_t slot);
// A session ended: the held pours are dropped unanswered, the counters and the transient state go; the entries stay until the
// world changes.
void OnDisconnect();
// The bound of a held pour: one test per tick while none is held.
void Tick();

// ---- the holder (client) ----

// The host's number for one of this player's items: the held item and the inventory record of that key take it.
void OnState(const coop::net::ItemContentStatePayload& p);

namespace dev {   // read by the drill (coop/dev/item_contents_drill)
// The entry's number and where it came from. False when there is none.
bool EntryOf(const std::string& guid, const std::wstring& key, float& value, Source& source);
// Counters of this host session.
struct Counts {
    uint32_t seededObserved = 0, seededClaimed = 0, seedBounded = 0, seedRefusedSquat = 0, seedRefusedOwner = 0;
    uint32_t paidShort = 0, pending = 0, pendingDrained = 0, pendingRefused = 0;
    uint32_t gateRefused = 0, gateAllowed = 0, dropWritten = 0, dropReleased = 0, dropRefusedOwner = 0;
    uint32_t statesSent = 0, statesApplied = 0, amended = 0;
};
Counts CountsNow();
// A drill wrote a counted item into a client's hand by its own record (coop/dev/drill_hand), so the host saw no take of it: the
// OBSERVED entry that take would have made, under the key the drill gave the record, set to `value` over whatever stood. False
// when `slot` has no GUID, `cls` is no counted class or the value is not a number. Host, game thread.
bool SeedStaged(uint8_t slot, const std::wstring& key, const wchar_t* cls, float value);
// The amender's own check: a blob parsed and written back with nothing changed is byte-identical to what came in, so the
// rewrite touches only the numbers it means to. False, with `why` set, when the blob does not parse or the bytes differ.
bool AmendRoundTrips(const std::vector<uint8_t>& blob, const char** why);
}  // namespace dev

}  // namespace coop::item_contents
