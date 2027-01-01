// coop/dev/desk_blast_drill_detail.h -- what the desk blast drill's two halves share: the words, and what a peer does for
// itself (defined in desk_blast_drill.cpp). The guests' half is desk_blast_drill_guest.cpp. The desk's slots and hands
// are read through the module drill's world half (physmods_drill_detail.h). Game thread.
#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::desk_blast_drill::detail {

// A marker is a word in the top byte, the sender's slot below it and a value in the low half. The host's word carries the
// step's slot in the value's low byte and its own argument above. A guest does the word and answers with its report: its
// counts since the last Mark, the slot's byte, its hand and bag, where it stood when it last acted (from the slot, in
// cm), then Done with its flags.
enum class Word : uint8_t {
    Reds = 1, Asks, Dissolved, Blasts, Byte, Tally, AtX, AtY, AtZ, Done, Stuck,              // a guest to the host
    Cold = 20, Stand, Hand, On, Mark, Press, Use, Drop, Throw, Grab, LetGo, Report, Ended,   // the host to a guest
};

inline constexpr uint32_t kRedBlast = 1, kRedTouch = 2, kRedKeep = 4;

// Done's flags.
inline constexpr uint32_t kHot = 1;       // its desk reads hot
inline constexpr uint32_t kNearDesk = 2;  // it stands within 400 cm of a desk slot, or its place did not read

uint32_t Token(Word word, int senderSlot, uint32_t value);
void Say(coop::net::Session& s, Word word, uint32_t value);              // a guest to the host, the host to every guest
void SayTo(coop::net::Session& s, int slot, Word word, uint32_t value);  // the host to one guest

bool NearDesk(void* player);  // what kNearDesk says
void TurnDeskOn();            // the desk's cold swap switch written back to what the save's rule says; untouched when that does not read

// The local player's get-up by itself, on for the run and put back after it: a blast knocks the player down.
struct Getup {
    bool taken = false, was = false;
    void Take(void* player);
    void Give(void* player);
};

void GuestTick(coop::net::Session& s);
void GuestReset(uint32_t fromMarker);  // the words before `fromMarker` are not this client's

}  // namespace coop::dev::desk_blast_drill::detail
