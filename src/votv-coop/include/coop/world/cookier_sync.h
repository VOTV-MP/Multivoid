// coop/world/cookier_sync.h -- the Cookier's walk is the host's, on every player's machine.
//
// The Cookier (cookier_C) stands placed in the map, its actor hidden for good, so no player sees it: its steps are
// heard and its cookies found. The eventer's `cookier` row runs its runTrigger: it switches its mesh on, walks its
// `walkpath` point by point, drops cookies on the way, and past the last point switches the mesh off. The eventer runs
// on the host alone, so a client had the cookies without the steps. HOST: the Cookier is enrolled on the world-actor
// lane when its mesh goes on and released when it goes off, so the lane's own spawn, pose, join snapshot and destroy
// are its walk on every client. CLIENT: the copy's mesh is on and it ticks for its footsteps, with its cookie drop off.
// The save keeps a walk in progress and its load runs it on, so a joiner's own placed Cookier would walk beside the
// copy: a client's own runs are refused (coop/world/spawn_authority, whose watches stand before a save loads). Game
// thread.

#pragma once

namespace coop::net { class Session; }

namespace coop::cookier_sync {

inline constexpr const wchar_t* kCookierClass = L"cookier_C";

// The host's watches on the walk's start and on each arrival. Once per process; the session is stored on every call.
void Install(coop::net::Session* session);

// CLIENT, the world-actor lane's: a mirror was made.
void OnMirrorMaterialized(void* actor);

// Whether `cookier`'s mesh is on: it walks. The actor stays hidden all the same.
bool Shown(void* cookier);

}  // namespace coop::cookier_sync
