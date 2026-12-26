// coop/skin_file/skin_maker.h -- a skin file made into the mesh and the picture a body wears: this player's own, read
// from the library, and the one the server gives out, held by the caller (coop/server_skins). Both share the queue and
// the made skins, so the same bytes are built once.
//
// An Ask answers from memory: a skin already made and still alive, or a failure kept, or else it queues the skin and says
// Making. Tick makes the queued ones, one skin at a time and one step a tick: once a process the game's skeleton is read
// off Dr. Kel's own mesh; the file is read, checked and built into a pak on coop/skin_file/skin_worker, the pak written
// to ModDataDir()/skins/built/<process id>; then the game thread mounts it, loads the mesh, unmounts and deletes it, and
// makes the picture's texture. The last four skins made or asked for are kept from collection; a body keeps the one it
// wears, and a collected one is made again at its next ask. A failure is kept until the folder is read again, and one of
// the skeleton until the world changes too.

#pragma once

#include "coop/player/file_skin_source.h"

#include <memory>
#include <string>

namespace coop::skin_file {
struct Skin;
}  // namespace coop::skin_file

namespace coop::skin_file::maker {

// Whether this player's skin `name` can be worn now, with its mesh and picture when it can: Yes only while the library
// holds its file as ready. Game thread.
coop::file_skins::Answer Ask(const std::string& name);

// The same for the server's skin, made of `skin`, which is only read. A build of one starts at most once a second and
// after this player's own queue. Game thread.
coop::file_skins::Answer AskServer(const std::shared_ptr<const Skin>& skin);

// The server's skin is wanted no more (its row went, or skins may not be shown): what was asked of it and what failed
// of it are let go, and a build of it under way keeps no failure. Game thread.
void ForgetServer();

// The frame tail, in every world: the queued skins made. Nothing is done while none is queued. Game thread.
void Tick();

// Whether a skin is queued or being made. Game thread.
bool Busy();

// The kept failures are let go: the skin folder is being read again. Game thread.
void ForgetFailures();

}  // namespace coop::skin_file::maker
