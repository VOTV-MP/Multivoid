// coop/world/sound_catalog.h -- the sounds the relay (coop/world/sound_relay) may carry, as a table every peer builds the
// same way, so the wire names a sound by its place in the table and never by a path.
//
// An entry is every distinct sound the game's `list_physSound` table names in its impact column (what a melee hit plays for
// the struck material), plus the vent knocker's knock, the church's bell, a lightning analyzer's spark, a small
// fireball's burst and the players' own sounds: a scrubbed grime decal's squelch and what the game plays to one player alone (a held item's, the body's, a
// mined vein's or crystal's, a safe's dial's, a salt lamp's and a trampoline's). A sound's name is compared without case everywhere (`key`), since each
// machine's game keeps the spelling it met first: the entries are sorted by key, so the order is the same on every peer
// whatever order the game's table stores its rows in, and a peer's table is identified by a digest of the keys (FNV-1a
// over the sorted keys joined by newlines): a receiver whose own digest differs drops the sound. Each entry carries what
// the game does with it: the callers that play it, its falloff, and the volume and pitch range its callers pass (read
// from the Blueprint calls), so the host judges a client's ask by the index alone and a sound is never taken from a value
// the sender wrote. MTA's sound id (playSoundFrontEnd's 7-bit id) and Source's sound precache index are the same idea:
// an index into a table both sides hold. Game thread.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::sound_catalog {

// The Blueprint callers a sound may come from, as bits.
enum Caller : uint16_t {
    kAttack = 1,   // mainPlayer_C::attack: the struck material's impact sound, from the player's own machine
    kKnock  = 2,   // kocker_C::knock: the vent knocker, an actor of the host's world
    kBell   = 4,   // church_C's bell, an actor of the host's world
    kGrime  = 8,   // grime_C's clean: a scrubbed decal's squelch, from the machine whose player cleaned it
    kHand   = 16,  // a held item's PlaySound2D (cleaning, a tool's use, a gun's fire), sent placed at its player, from its machine
    kSpark  = 32,  // lightningHeightAnalyzer_C's sparks, an actor of the host's world
    kBody   = 64,  // the player's own body's PlaySound2D, sent placed at the player, from its machine
    kDevice = 128, // a mined vein's, a crystal's, a safe's dial's or a salt lamp's PlaySound2D or a trampoline's spring, sent placed at
                   // it, from the machine at it
    kIgnite = 256, // fireball_mini_C's burst, an actor of the host's world
    kThrown = 512, // propThrown_C's hit: the struck material's impact sound, of the host's world
};

struct Entry {
    std::wstring   path;         // the sound's object path (ue_wrap::object_path::Of): what is loaded and logged
    uint16_t       callers;      // the Caller bits allowed to play it
    const wchar_t* attenuation;  // the attenuation asset's path, or nullptr: none, or the near falloff (nearOnly)
    float          volumeMin, volumeMax;
    float          pitchMin, pitchMax;
    bool           nearOnly;     // a small sound, heard near it alone (prop_sound::NearFieldAttenuation)
    std::wstring   key;          // `path` without case: what entries are sorted, digested and found by
};

inline constexpr const wchar_t* kSpringPath = L"/Game/audio/boing.boing";   // a trampoline's

// [dev] What the row sound_table_red changes in this peer's table, read once; the drill reads it for its reds.
struct TableRed {
    uint16_t callersOff = 0;   // Caller bits taken off every players' sound; one left with none is not added
    bool    nearOff = false;  // no sound takes the near falloff
    bool    spelling = false; // the impact sounds' paths in capitals: another machine's spelling, the same table
    bool    digest = false;   // their keys in capitals too: a table of another digest
};
const TableRed& DevRed();

// Builds the table when it is not built, and says whether it is. A table that cannot be read yet (the game's own is not
// loaded, or its reflection does not resolve) is tried again by the next call, at most every 3 s, and the cause is said
// once. A table whose layout or data is not what the reader expects (a member
// missing, the walk and the engine's own column disagreeing, a sound named twice) is said once and not read again: no
// retry changes it, and this peer relays no sound.
bool Ready();

// The table's digest and size; 0 while it is not built.
uint32_t Digest();
size_t   Size();

// The 1-based index of the sound at `path`, in any case, or 0 when the table holds none (or is not built).
uint16_t IndexOf(const std::wstring& path);

// The entry at the 1-based `index`; nullptr for 0, past the table, or while it is not built.
const Entry* Find(uint16_t index);

// The first index whose entry allows `caller`, in table order; 0 when none (or not built).
uint16_t FirstFor(uint16_t caller);

// What a peer's SoundAt names, checked against this table.
enum class Resolve : uint8_t {
    Ok,        // `entry` is the sound
    NotReady,  // this peer's table is not built
    Digest,    // the sender's table is not this one
    Index,     // the index names no entry
};
Resolve Lookup(uint32_t senderDigest, uint16_t index, const Entry*& entry);

// `volume` and `pitch` held to the entry's range; a value that is not a number reads as the range's low end.
void Clamp(const Entry& entry, float& volume, float& pitch);

}  // namespace coop::sound_catalog
