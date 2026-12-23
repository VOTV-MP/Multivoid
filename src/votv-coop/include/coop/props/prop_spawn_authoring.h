// coop/props/prop_spawn_authoring.h -- did a PLAYER author this prop birth, or did the game?
//
// A client's world mints keyed props constantly with nobody asking: spawners, a dirthole, a
// lightning strike, an impact, lib_C::replaceProp. Each resolves the same catalog and finishes the
// same GameplayStatics spawn the sandbox spawn menu does, and none may cross -- every peer's game
// makes its own, so an intent per birth would double the world. So the drop-intent lane cannot
// admit by CLASS; the discriminator is WHO ASKED. Background:
// docs/coop-entity-expression-map.md, "Who asked, for a client's fresh birth".

// The four player spawn verbs, read from bytecode on the shipped pak. The MENU: ui_spawnmenu_C::spawn calls
// gamemode->spawnPropThroughGamemode, a verb replaceProp and the impact component call too, so it is identified by
// its CALLER, through a script-body gate watch. The TOOLGUN, the HACKSAW and the PRY (pryingCrowbar_C::End, the
// crowbar it hands back) finish their own spawns in one ubergraph or End, so the native seam's caller frame names
// them.

// Gameplay layer (principle 7): reaches the engine only through ue_wrap. Game thread only -- the
// gate and the native seam both hand their callbacks the VM's live frame.

#pragma once

namespace coop::prop_spawn_authoring {

// Install the script-body gate watch on the gamemode's spawn verb. A no-op on the host, which
// never asks the question: its own births are the shared world whoever asked for them. Idempotent
// and retry-throttled while mainGamemode_C is unresolved (it loads on gameplay entry). Safe to
// call every subsystem-install tick. Game thread.
void Install(bool isClient);

// Is the birth the caller is looking at RIGHT NOW authored by a player's own spawn verb? Call it
// from inside a FinishSpawningActor post callback and nowhere else: it reads that callback's
// calling frame (ue_wrap::ufunction_hook::CurrentCallerFrame) and this thread's open menu
// bracket, both of which mean nothing outside one. False when neither verb is on the stack, which
// is every ambient spawn the world makes for itself. Game thread.
// A fun gun's own bullet function (prop_funGun_C's fireBulletPrimary or fireBulletSecondary, or a gun of its family that
// overrides one) is a spawn verb too: the prop it fires (the flare gun's flare, the nerf gun's dart, the prop gun's prop)
// is a player's birth. A shot actor of the shots lane (the rocket, the sticky bomb, the crossbow's bolt) is not: it
// stays the shooter's own and watchers see a show copy (coop/shots).
// `born` is the actor that callback is looking at: while an ATV's unscrew of its battery runs (below), the battery prop it
// spawns is recorded and still reported as no player's birth. Game thread.
bool BirthIsPlayerAuthored(void* born);

// Is it a birth the game makes round this machine's player alone? The forest's drops (pineconeSpawner_C rolls a point round the
// local camera: a pinecone, a stick, a crystal, forage) and a crushed roach's husk (cockroachMaster_C's dedt and tryCrush). No
// other peer's game makes it, so it crosses to the host as a player's does; unlike a player's it stays under the load gates,
// since a drop lost in a join is one of many. Same call site and thread as BirthIsPlayerAuthored.
bool BirthIsOwnEffect(void* born);

// An ATV's unscrewPanel is starting on this client (`unscrewFn`, the watched body), and whether it is the battery's
// branch (no tire looked at, a battery fitted). That branch spawns a battery prop on this client's game alone, which the
// host's own spawn replaces, so it is recorded as it is born (BirthIsPlayerAuthored) and never crosses. A tire's branch
// spawns a wheel, which is not recorded. A record a body without a POST left is destroyed here, with no destroy sent. Called from
// coop/interactables/atv_gate's pre callback. Game thread.
void NoteAtvUnscrewBranch(void* unscrewFn, bool batteryBranch);

// The unscrewPanel body ended: the battery prop it spawned on this client (null when it spawned none or it is gone), and the
// record and the branch cleared. Called from coop/interactables/atv_gate's post callback. Game thread.
void* TakeAtvUnscrewBattery();

// Session teardown: a battery prop still recorded is destroyed (no destroy sent); report both columns of the caller tally --
// the menu's calls, which crossed as intents, and every other caller's, which stayed local -- and zero it. The watch and the
// resolved UFunctions stay: they name the game's own classes, not this session's world. Game thread.
void Reset();

namespace dev {   // called only from src/coop/dev/
// CLIENT: how many births BirthIsOwnEffect has recognised (its red counts too), and the latest one's actor, null once gone.
unsigned OwnEffects();
void* LastOwnEffect();
}  // namespace dev

}  // namespace coop::prop_spawn_authoring
