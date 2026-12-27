// coop/player/local_body.h -- the LOCAL player's body skin (first-person immersion).
//
// The local pawn's visible body -- torso and legs when looking down, and the mirror reflection
// -- must wear the SAME skin the player's puppet wears on other peers; otherwise a player sees
// the stock scientist's torso under their own camera while everyone else sees their chosen
// skin. This module is the single owner of the LOCAL skin choice: the pick, and the backup, the
// shipped skin shown in the pick's place where it cannot be worn, by peers and by this body. A
// pick of the player's own skin file is worn here by its file, and this body shows the backup while
// the file is being made. Guests see it only when this player is the host and gives the file out
// (coop/server_skins); any other peer sees the backup.

#pragma once

#include "coop/net/skin_record.h"
#include "coop/subscription/subscriber_list.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::local_body {

// Boot wiring (harness bring-up thread, before the net pump sends a Join):
// the persisted pick (multivoid.ini player_skin=) and backup (player_backup_skin=).
void SetInitialSkin(const std::string& pick, const std::string& backup);

// The local skin name (game thread -- the Join builder / puppet baseline path).
const std::string& LocalSkinName();

// The name this body wears here: the pick, else the backup, else the stock body (game thread; it may load).
const std::string& BodySkin();

// Render-thread-safe copy of LocalSkinName.
std::string LocalSkinNameCopy();

// Render-thread-safe copy of the backup: the shipped skin shown where the pick cannot be worn.
std::string LocalBackupSkinCopy();

// How often "Only you see this skin" has been said in this process, for a drill. Game thread.
uint32_t SaidOnlyYou();

// The skin folder holds no good file of the pick, a skin file (coop/skin_file says so after a walk of the folder): the
// player is told they wear their backup, once a process per such name. The pick is kept, so a file put back is worn
// again. Game thread.
void SayPickGone();

// How often that has been said in this process, for a drill. Game thread.
uint32_t SaidPickGone();

// A session ended: what was said once a session may be said again. Game thread.
void OnSessionEnd();

// The one listener of this player's picks (coop/server_skins): `picked` before the pick's record is composed, `announced`
// after it was sent. Game thread.
struct PickListener {
    void (*picked)(const std::string& name) = nullptr;
    void (*announced)() = nullptr;
};
void SetPickListener(const PickListener& listener);

// Composes the record again and announces it when it moved: what the server gives out of this player's file changed.
// Game thread.
void RemakeRecord();

// What peers are told about this player's skin, made of the pick and the backup (game thread).
// Composed when either changes, so a per-tick reader costs no allocation.
const coop::net::SkinRecord& LocalSkinRecord();

// The player's pick moved (a pick of the Settings page or of the skins screen, a worn file renamed or removed), or this
// body fell back to a stand-in for the pick or came back to it: LocalSkinName and BodySkin are to be read again. Called
// on the game thread. Add sites (harness boot): ui::mod_settings::InstallProfile, ui::skins_screen::Install.
extern coop::subscription::SubscriberList<> skinMoved;

// The pristine kel USkeletalMesh of the CURRENT pawn generation (captured
// before any swap). Null until the local pawn is dressed. Game thread.
void* NativeBodyMesh();

// A skin pick (the Settings > Multiplayer: Profile section's Apply): validate, persist to ini, post the local
// apply to the game thread, announce SkinChange to the session (if connected). A shipped pick becomes the
// backup too.
void RequestSkin(const std::string& name);

// A backup pick (that section's second row): a shipped skin, persisted, worn here where the pick cannot be, and
// announced when what peers are told changes. False, said, for a name no build ships.
bool RequestBackupSkin(const std::string& name);

// net_pump wiring (subsystems tick site). Install stores the session pointer
// (cheap per-tick re-store, the chat_sync shape); Tick applies/converges.
void Install(coop::net::Session* session);
void Tick();

}  // namespace coop::local_body
