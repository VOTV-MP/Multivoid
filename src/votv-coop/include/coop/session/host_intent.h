// coop/session/host_intent.h -- "the next Play the game runs is a hosted one": the host intent, from the click that arms it to the
// world that starts the session.
//
// Hosting is the game's own Play. The player picks the slot on the game's Start game screen and asks to host; this module arms an
// intent, runs the game's Play on that slot screen, and follows the one load it starts until its world is up, then hands the
// start to host_start. The intent binds to the game's loadLevel by what the game did (the slot screen asked, the slot is the
// armed slot, the save is the one the Play loaded), so a plain Play, a cancelled one, a version panel left open or a load of
// another world never starts a session. A plain Play stays single player exactly as without the mod: nothing is armed, no master
// is asked. The script gate is held from the arm to every end of the intent, so the loadLevel watch sees the load. Every reader
// and writer runs on the game thread, so the intent needs no lock.

// States, each change one `hs:` line:
//   NONE             no intent;
//   PENDING-LOAD     armed and the Play under way: the game loaded the slot and its loadLevel is yet to come;
//   PENDING-VERSION  the slot's save is of another game version: the game's Launch-anyways panel is open and decides;
//   BOUND            the game's loadLevel for this intent ran; the world it opens will start the session.
//
// A drop the player did not call off, after their Play stood, leaves them in the world they meant to host: the next Gameplay edge with
// no session and no join says so, once (host_notice::SayPlayingAlone). The menu forgets it, and so does a new arm.

#pragma once

#include <string>

namespace coop::net { class Session; }

namespace coop::host_intent {

// Every state has an ending the world announces: a PENDING intent ends at a world change that did not bind, a BOUND one at the
// Gameplay edge that consumes it or at a later world that settles as not Gameplay (the menu), whichever comes.
enum class State { None, PendingLoad, PendingVersion, Bound };

// What the host window asks of a hosted session: host_start::StartHostingWorld's arguments but the slot, which is the game's.
struct Values {
    std::string name;            // the session's name, UTF-8
    bool        listed = true;
    std::string password;        // empty: anyone may join
    bool        direct = false;  // an open port; false = Automatic (brokered)
};

// The session a bound intent must find stopped when its world is up. Handed over at boot, like every module that reads it.
void SetSession(coop::net::Session* session);

// Register the loadLevel and version-panel watches and the world listeners, once the script gate is installed; a latched read after
// that. The frame tail calls it. Game thread.
void Install();

// Arm an intent on the MAIN MENU's slot screen `screen` with its selected slot, and take the script gate's hold. False, with `why`
// for the player (nothing armed), when `screen` is not that screen or no slot is selected. An intent already armed is dropped
// first (superseded). Game thread.
bool Arm(void* screen, const Values& values, std::string& why);

// Run the game's own Play on the armed slot screen and read what it did in the same frame. The intent becomes PENDING-VERSION when
// the Launch-anyways panel opened, PENDING-LOAD when the Play loaded the armed slot, and is dropped (witness) for anything else:
// the Play returned early. True while the intent stands. Game thread.
bool Play(std::string& why);

State CurrentState();

// Whether the intent holds the script gate now: true from the arm to every end of the intent, false with none. A drill reads it.
bool HoldsGate();

// Counts since boot, for a drill, and the reason of the last drop (a literal; "" before any).
struct Tally {
    unsigned armed = 0;
    unsigned bound = 0;
    unsigned dropped = 0;
    unsigned consumed = 0;
    unsigned worldReadyNoIntent = 0;
};
Tally Tallies();
const char* LastDropWhy();

}  // namespace coop::host_intent
