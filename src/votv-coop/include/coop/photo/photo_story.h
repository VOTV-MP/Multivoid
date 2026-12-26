// coop/photo/photo_story.h -- what a client's player sets off in the Photography Plus mod outside its saved values.
//
// THE HOST RUNS THE STEP. Some of the mod's steps start where a player looks or presses, on that player's copy alone, and
// make or remove things of the world: the still-life of a delivery comes loose, a paper unfolds, a camera cuts the power.
// What a client's copy makes the host never sees, while the mark that it happened is shared, so the thing was lost for
// good. On a client such a step is refused and asked of the host by its name, and the host's own copy does it.
//
// Three smaller things of the kind. A client's ModActor starts story events from its own tick, where there is no function
// to refuse, so the switches it reads are kept down. The place the photo task is judged against is in no saved value: the
// host's crosses beside them (photo_progress_wire's FromView). And a thing a player makes by hand with one of the mod's
// tools is that player's birth (IsPlayersAct, asked by coop/props/prop_spawn_authoring).
//
// Game thread throughout.

#pragma once

#include "coop/photo/photo_progress_wire.h"

#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::photo_story {

// Store the session and register the watches. Idempotent.
void Install(coop::net::Session* session);

// CLIENT, each game tick: the switches down, and once a second the host's view of the task in place.
void Tick();

// HOST: a client's ask of the step `id` about the prop of key `key`. False when it is refused.
bool HostRun(const std::wstring& id, const std::wstring& key);

// HOST: the task's view as values, to go with the saved ones; empty when the mod is absent.
std::vector<coop::photo_progress_wire::Value> HostView();
// HOST: at most once a second true, for whoever compares HostView with what was sent.
bool HostViewDue();

// CLIENT: one of the host's view values.
void TakeView(const coop::photo_progress_wire::Value& v);

// Is `fn` a function of the mod's by which a player makes a thing with their own hands? For a birth's calling frame.
bool IsPlayersAct(void* fn);

void OnDisconnect();

// [dev] The drill's red: nothing here acts.
void DevSetOff(bool off);

}  // namespace coop::photo_story
