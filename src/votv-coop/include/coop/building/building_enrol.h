// coop/building/building_enrol.h -- the host's Building rows for the pieces it already has.
//
// A New Game's level holds a customWall_C and five poster_C, and a loaded save holds every wall, nail, poster
// and rug built in it. None was born through a seam the mod watches, so none has an element row until the host walks the
// world for them: at each joiner's connect replay and when the host's registry is re-seeded. A piece gets a row
// named by its actor_save key and typed by its class, once (an actor that has a row is left alone). The host is the
// key authority, as for props: a piece whose key another live actor holds is re-keyed before its row is made, and the
// row keeps the key it was found with (Building::OrigKey), since a joiner's copy of the piece still carries that one.
// A piece with no key, or one too long to name on the wire, has no row and is counted. Game thread.

#pragma once

#include "coop/element/element.h"  // ElementId

#include <string>

namespace coop::building_enrol {

// A key a piece can be named by on the wire: not empty, not "None", at most 31 characters (a WireKey's data) of
// printable ASCII.
bool WireableKey(const std::wstring& key);

// Called for each live piece the walk meets: its actor and its class.
using PieceFn = void (*)(void* ctx, void* actor, void* cls);

// Every live building piece of the current world (nail_C, customWall_C, customWall_unfinished_C, poster_C, rug_C and
// their subclasses; never a child actor), one call each. By the object index, drained first so a piece spawned this frame is listed, else by the object array. False, and
// nothing called, when the walk cannot answer now (no current world, or off the game thread): a caller that turns
// the walk into a decision takes false as "decide nothing". Game thread; `fn` creates and destroys nothing.
bool WalkLivePieces(PieceFn fn, void* ctx);

// HOST: the row of one live piece, made when it has none (the key it carries, made unique when another live actor holds
// it, as for the walk below). Returns the row's element id, the one it already held or the one made; kInvalidId off the
// host, for a dead actor, for a piece with no key a joiner could be told, and when the registry has no id left. The
// birth lane enrols a piece the moment it finishes; the walk below calls the same body per candidate. Runs a Blueprint
// body on a re-key, so never from a walk's callback.
coop::element::ElementId EnrolPiece(void* actor);

// HOST: a row for every live piece that has none. Returns how many rows were made. Called from the connect replay and
// the registry's re-seed; idempotent. A no-op off the host.
int EnrolLivePieces();

}  // namespace coop::building_enrol
