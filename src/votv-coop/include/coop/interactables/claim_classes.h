// coop/interactables/claim_classes.h -- the classes of the device claim keys, and the rules the host holds a key to.
//
// A claim key belongs to a class: the signal desk, the SAT consoles, a notebook. A class is a rule the HOST applies when
// it grants or ends a claim of any key that matches it -- how many rows of the class one peer may hold, how long a row
// may stand before the host asks its holder to end it, how long the holder has to answer before the host ends it
// itself, and how long a peer whose claim the host ended is refused the key again. A key that matches no class is not
// claimable at all.
//
// The owners of the keys register their classes from their Install, once each (a second registration of the same
// word and match replaces the first, so a lane can set its own rules later). A rule's numbers of 0 mean "no limit";
// a class registered with only its name and match claims as before the classes existed.
//
// Lookup is exact first (`desk` matches "desk" only), then the longest prefix (`sat` matches "sat_" and what
// follows). Game thread.

#pragma once

#include <cstdint>
#include <string>

namespace coop::claim_classes {

// A class's revision provider: the revision of the object `key` names, asked of the HOST when it frees a row of the class
// (the free carries it on the wire). Game thread; it must not call back into the claim table.
using RevisionFn = uint32_t (*)(const wchar_t* key);
// A class's validator: false when `key` names nothing the class can hold, or nothing `slot` (the claimant) may hold. The HOST
// asks it in a grant, before the row changes. Game thread; it must not call back into the claim table.
using ValidateFn = bool (*)(const wchar_t* key, uint8_t slot);

// Whether this CLIENT's claim of `key` is not to be sent yet: the host does not know the object. Asked at the claim and then each
// tick while it waits; the claim stands here meanwhile. Game thread; it must not call back into the claim table.
using WaitsFn = bool (*)(const wchar_t* key);

enum class Match : uint8_t {
    Exact,    // the key is the word
    Prefix,   // the key starts with the word and an underscore
};

inline constexpr uint32_t kDefaultEndBoundSec = 10;

struct Rule {
    const wchar_t* word = L"";     // a string that outlives the registry (a literal)
    Match match = Match::Exact;
    uint16_t maxPerSlot = 0;       // rows of this class one peer may hold; 0 = no cap
    uint32_t ageCapSec = 0;        // the host asks the holder to end a row older than this; 0 = never
    // The host ends a row this long after its end request, unanswered. Divergence from MTA
    // (CUnoccupiedVehicleSync.cpp:59-81): MTA revokes at once; a claim
    // here guards an open screen or a write in flight, so the holder is asked first and has this long to end it.
    uint32_t endBoundSec = kDefaultEndBoundSec;
    // The host refuses the peer the key this long after the host asked it to end its row (the row ended on the request
    // or at its bound); 0 = no refusal.
    uint32_t cooldownSec = 0;
    RevisionFn revisionOf = nullptr;   // the free of a row of this class carries its revision; null = zero
    ValidateFn validate = nullptr;     // a grant of a key it refuses is refused as an unknown class; null = no check
    WaitsFn waits = nullptr;           // a client's claim of a key it holds back goes out later; null = at once
};

// Add the rule, or replace the rule of the same word and match.
void Register(const Rule& rule);

// The class of `key`: false when none matches.
bool Lookup(const std::wstring& key, Rule* out);

// The two rules are one class.
bool SameClass(const Rule& a, const Rule& b);

}  // namespace coop::claim_classes
