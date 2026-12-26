// coop/dev/own_skin_drill_detail.h -- [dev] what the own skin drill's files share: its fixtures and the checks every arm
// takes. A private header of coop/dev/own_skin_drill*.cpp; the server skin drill takes its files and body checks from it
// too. The waits run on the drill thread and end on an event; their bounds only say INVALID. A verdict is
// coop/dev/drill_turns'.

#pragma once

#include <string>

namespace coop::dev::own_skin_drill {

inline constexpr const char* kTag = "own-skin";
inline constexpr const char* kBackup = "kerfur_maid";  // the shipped skin the host shows the others
inline constexpr int kLoads = 15;                      // the menu arm's fixtures load00..load14

// ---- the fixtures ----

// own_skin_dir/<from> copied into the skins folder under the drill's name for `as`. False, and said, when it cannot be.
bool Put(const std::string& from, const std::string& as);
// Put, with the file marked as an adult one, which a host gives out to nobody.
bool PutAdult(const std::string& from, const std::string& as);
bool PutFolder(const std::string& from);   // every .mvskin of own_skin_dir/<from>, under its own name
void Delete(const std::string& as);        // one of the drill's files taken out
void TakeOut();                            // every file of the drill's, this run's and an earlier one's
std::string Leaf(const std::string& as);   // the drill's file name for `as`
std::string NameOf(const std::string& as); // the skin name of the put file's bytes, empty when it cannot be read

// The folder is read again and waited for; true when the drill's file `as` is listed, checked and good, `name` its skin.
bool Listed(const std::string& as, std::string& name);
bool AllRead();  // game thread: no walk runs and no listed file is still being checked

// ---- the bodies ----

// Both of the body's meshes are the file skin `name`'s. Game thread.
bool WearsFile(void* body, const std::string& name);
// Both of the body's meshes are the shipped skin's. Game thread.
bool WearsShipped(void* body, const std::string& skin);
std::string MeshOn(void* body);  // the path of the body's visible mesh, for a verdict's words. Game thread
void* MyBody();                  // this machine's player. Game thread
// This player's body comes to wear the file skin `name`; false and said when the maker cannot make it, or never does.
bool WaitWorn(const std::string& name);

// A window shot when the row own_skin_shots asks for one; false, and said, when it was asked and not written.
bool Shot(const char* name);
// How many builds of the skin `name` this process's log says the maker finished; with an empty name, of every skin.
int Made(const std::string& name);
// The game's own lines: true when this process's log holds no skin file's name.
bool LogNamesNoFile();

// ---- the arms ----

void RunWear(bool join);  // the host of wear and of join
void RunGuest();          // their guest
void RunFiles();
void RunMenu();
void Restore();           // the settings as they stood at boot, and the drill's files taken out

}  // namespace coop::dev::own_skin_drill
