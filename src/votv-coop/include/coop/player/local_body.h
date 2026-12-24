// coop/player/local_body.h -- the LOCAL player's body skin (first-person immersion).
//
// The local pawn's visible body -- torso and legs when looking down, and the mirror reflection
// -- must wear the SAME skin the player's puppet wears on other peers; otherwise a player sees
// the stock scientist's torso under their own camera while everyone else sees their chosen
// skin. This module is the single owner of the LOCAL skin choice: the pick, and the backup, the
// shipped skin shown in the pick's place where it cannot be worn, by peers and by this body.

#pragma once

#include "coop/net/skin_record.h"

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

// What peers are told about this player's skin, made of the pick and the backup (game thread).
// Composed when either changes, so a per-tick reader costs no allocation.
const coop::net::SkinRecord& LocalSkinRecord();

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
