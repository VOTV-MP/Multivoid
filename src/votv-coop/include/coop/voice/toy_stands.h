// coop/voice/toy_stands.h -- which repeater toy each player's voice sounds from now, and where it stands. Game thread.
#pragma once

namespace ue_wrap { struct FVector; }

namespace coop::voice::toy {

class Table;

namespace stands {

// Found anew from the machine's copy of the table at each voice tick; an answer is good within that tick alone.
void Find(const Table& copy);
void Clear();
// The toy `slot`'s voice sounds from, standing here (a recording of theirs plays, or they stream to it), and where it
// stands. Null and false when none.
void* ActorOf(int slot);
bool PlaceOf(int slot, ue_wrap::FVector& at);

}  // namespace stands
}  // namespace coop::voice::toy
