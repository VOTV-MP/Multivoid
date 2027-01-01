// coop/props/hung_list.h -- the props that hang on this host: one a player let go asleep (the game's lockObject) at the
// place it was fixed, and one a pin or nail holds. A release and a nail note them here; coop/props/hung_props reads them.
// Game thread.

#pragma once

#include <cstddef>

namespace coop::hung_list {

// False under [dev] hung_off: no copy sleeps at a release, and nothing that hangs is followed.
bool Enabled();

// A prop its flags do not hold: a frozen or static one stays where it is on every copy without help.
bool Follows(void* actor);

// HOST: `actor` hangs where it stands now. Kept over a session's end, since it hangs for the next one's guests too.
void NoteFixed(void* actor);
void NotePinned(void* actor);

// What becomes of a visited prop: it stays as it was noted, it is noted where it stands now, or it is forgotten.
enum class After { Stays, NotedHere, Forgotten };

// Calls `fn` for up to `most` noted props, each call going on where the last one stopped; `moved` tells that the prop is no
// longer where it was noted. One that is gone is forgotten, and so is one that is not pinned and that its flags hold now. `fn`
// must note nothing.
void Visit(After (*fn)(void* actor, bool moved, bool pinned), size_t most);

}  // namespace coop::hung_list
