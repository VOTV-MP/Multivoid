// coop/dev/dish_server_drill_repair.h -- what the repair arms' files of the servers' respawn drill share: the runs, the
// acts and readings on this machine's farm, and the settings screen's buttons. See coop/dev/dish_server_drill.h. A private
// header of coop/dev/dish_server_drill*.cpp (src tree, not include/).

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace coop::dev::dish_server_drill::repair {

// ---- the runs --------------------------------------------------------------------------------------------------

void RunHost(bool joinOnly);  // dish_server_drill_repair.cpp: the two peers' rows, the host's side; or a press and row 5
void RunGuest();              // dish_server_drill_repair_guest.cpp: the guest's side
void RunAlone();              // dish_server_drill_alone.cpp: the host with no guest

// ---- this machine's farm and pieces (dish_server_drill_stage.cpp) ----------------------------------------------
// Every function is for the game thread but Install, AwaitPasses, Args and Field. Boxes are named by their save key,
// the same on both peers.

struct Values {
    bool found = false;  // a live box of the key
    bool broken = false;
    bool damaged = false;
    int  minigame = 0;
    int  upg = -1;
    int  disc = -1;      // the slot's disc type; negative is empty
    std::string discKey;
};
Values ReadValues(const std::string& key);
std::string Say(const Values& v);  // `broken=<> damaged=<> upg=<> disc=<the disc's key, or empty>`

struct Ident {
    std::string key;
    void*   box = nullptr;
    int32_t index = -1;  // its slot in the object array
};
std::vector<Ident> DishBoxes();                // the dishes' live boxes
int Changed(const std::vector<Ident>& was);    // how many of them are now another actor, or gone
// The clean boxes (live, whole, level 0, empty slot): the level's own, by key; the dishes', in the dishes' order.
std::vector<std::string> CleanBoxes(bool dishes, const std::set<std::string>& exclude);

bool Break(const std::string& key);    // the game's own breakServer
bool Damage(const std::string& key);   // the box's `damaged` mark
bool Marker(const std::string& key, int k);      // a level box broken with the repair type 100+k
bool MarkerSeen(const std::string& key, int k);

struct Passes {
    uint64_t state = 0, upgrade = 0, disc = 0;
};
Passes ReadPasses();                      // how often the three lanes have passed here
bool AwaitPasses(const Passes& since);    // each has passed again; false after a bound. Drill thread

bool Spot(float side, ue_wrap::FVector& at);             // ahead of this player, `side` cm to its right
std::string SpawnErrorProp(const ue_wrap::FVector& at);  // a prop whose name has no row; its key, or empty
std::string SpawnDisc(const ue_wrap::FVector& at);       // a floppy disc; its key, or empty
bool PropLive(const std::string& key);
bool DestroyProp(const std::string& key);
bool SpawnWall(const ue_wrap::FVector& at);              // an unfinished custom wall
int  WallsNear(const ue_wrap::FVector& at);              // the unfinished walls standing within 2 m of the spot
bool Insert(const std::string& boxKey, const std::string& discKey);  // the box takes the disc by its own verb
bool Install(const std::string& boxKey);  // one upgrade spawned, taken in the hand and installed by the box's verb

std::vector<std::string> Args(const std::string& list);                 // parted by `;`
std::string Field(const std::string& text, const char* name);           // the value of ` name=` in an answer
std::string At(const ue_wrap::FVector& v);                              // `x;y;z`, as a command carries a spot
ue_wrap::FVector AtOf(const std::vector<std::string>& args, size_t from);

// ---- the settings screen's buttons (dish_server_drill_buttons.cpp) ---------------------------------------------

bool OpenSettings(std::string& why);   // the pause menu by the player's Escape, then its Settings button. Drill thread
bool Press(const char* specialCase);   // the screen's own handler for that button's slot. Game thread
void CloseSettings();                  // the game's own resume. Drill thread

}  // namespace coop::dev::dish_server_drill::repair
