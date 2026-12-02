# Deployables

## Purpose

The tools that leave a persistent actor behind: the grappling hook and rope, and the fishing rod.
The hook and rope hand off anchored hooks through the save; the host runs fishing actions and owns
the canonical cast state. A prop a hook drags is the props page's driven-prop channel
([props.md](props.md)). The nail gun, wall builder, timed explosives and physgun are not synced.

## How it works

Their shared shape: the owner keeps its previews, montages and ammo local; a commit becomes an
intent to the host, either the spawn of a persistent actor the host replays through the native
entry point or an action on an existing host-owned prop; the host mirrors the actor down; a late
joiner gets it from the save; a player-attached phase (climbing a hook, a cast) is an extension of
the player's own stream.

Fishing follows the same intent and mirror split: a client sends its aim segment and rod action to
the host, which validates reach and rate, then runs the rod verb on that player's held-item mirror.
The host simulates the line and catch decisions, and sends line length, float and hook poses, bait
and catch identity. Other peers display a parked line mirror. The host replays active casts to a
joining client after world-ready (`[RD]` from `prop_fishingRod_C` and `fishingRodString_C` reflection).

Five rules govern a mirror of a deployable, and the first four are the ones a first attempt at
the hook lane did not have in front of it:

- **A deployed actor descends from the save-participating base, so a mirror of one is written
  into the save unless it says otherwise.** The game's save walk asks every object implementing
  the save interface whether to ignore it, and that answer is a plain field on the base class.
  Set it on every mirror, in the deferred window before the spawn finishes. This bites hardest on
  the HOST, which holds mirrors of hooks its clients fired and owns the only save in the session.
- **Transitions are polled, not caught at a spawn hook.** The player's fire path is
  Blueprint-internal, and the player already holds a pointer
  to their own deployed hook. One field read is the whole discovery channel, and it is more
  precise than a class scan: a variant of the hook class is placed by the level and attaches
  itself on every peer, so a scan that adopts by class doubles it.
- **A mirror's Blueprint tick is cancelled, not merely disabled.** The deployed hook's tick reads
  the LOCAL player, so one frame of it on the wrong machine drags the viewer toward somebody
  else's hook. The class registers its tick while it spawns, so a disable can only land after;
  the interceptor on the dispatched body needs no window at all.
- **The actor's own save record is the handover payload.** It already carries both attach keys,
  both component names and the cable length, and the game's own load path resolves them in
  whatever world it lands in. Nothing about an anchor needs a format of ours.
- **The physics constraint exists on the host and nowhere else.** The deployed hook's tie is a
  PhysX constraint the game builds on whichever machine runs its attach verbs, and a constraint
  pulling a host-owned prop on a client is that client moving shared state the host never sees.
  So a client breaks every tie a hook builds on it, in the frame that built it (a post watch on `makeAttachments`, `[V]` on the rig: `hookdrag` on `72742a09`, every role),
  and the host builds a client's hook its real tie on the mirror it holds of that hook, against
  that client's puppet, from the bite the owner's state names. The client's own hook keeps its
  pull on the client's own player, which is a velocity write in the tick and not the constraint;
  its head still rides what it bit. Two players hooking one prop is then two host constraints on
  one host body, which is what single-player physics would do (`coop/items/hook_constraint`).

An anchored hook is taken back with the use key, as the game has it: the player's look takes one of its two spheres,
which the game leaves query-only, the pop-up offers the hook's one action, and `hook_C::actionOptionIndex` drops a hook
item at the player, puts it in the inventory and destroys the hook. A client's copy of an anchored hook -- the mirror
`HookAnchored` built, or the hook a joiner's save loaded -- keeps that collision, so the look takes it (the mirror's
was switched off before, and no client got the pop-up), but its pickup is refused there and asked of the host by the
hook's save key (`HookRetrieve`). The host takes its hook away without a drop when either end is within 200 uu of the
sender's puppet, with the authority's pads, and tells every client the hook is gone, naming the taker; the taker's
copy then runs the game's own pickup, so the item lands in that player's inventory, or at its feet when the inventory
is full, and every other copy goes. The host player's own pickup runs the game's and is told the same way: a copy a
joiner's save loaded has no other word that the hook went. A refused request is answered to its sender alone and the
copy stays; a client asks once per hook until the host's word for it comes, then may press again
(`coop/items/hook_retrieve`). A joiner's save is a photograph and the word is not sent to a slot before its world-ready,
so the host keeps the keys of the anchored hooks standing when each save is cut and, in that slot's connect replay, names
gone to it alone each one it has released, as the join's removes do for props (`join_window_baseline`). `[V]` on the rig (`coop/dev/hook_retrieve_drill`): a client takes
a mirror and a save-loaded copy, and the host takes its hook while the client holds each kind of copy; the reds fail,
`nocollision` with no pose of the aim fan putting the client's look on its copy, the reported symptom, and
`clientruns` in the press's own tick, with nothing asked of the host while the copy and an item are already there.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| a deployed hook, while its thrower still holds it | that peer | keyed by (slot, sequence); the others render a parked mirror |
| a deployed hook once both ends are anchored | the host | the thrower hands over the hook's own save record; it is a save actor from then on |
| a hook's tie, the physics constraint | the host | a client breaks every tie a hook builds on it; the host builds a client's tie on its mirror of that hook |
| an anchored hook taken back with the use key | the host | a client's pickup is asked of the host by the hook's save key; the taker's copy runs the game's pickup once the host has taken its hook away |
| fishing rod actions and active line simulation | the host | client actions are validated intents; the host runs the rod verb and replicates line and catch state |
| a fishing line display mirror | each receiving peer | a parked line actor follows the host's float, hook, length and bait state |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `HookState` | the owner to all, relayed | a hook that still belongs to the player who fired it, keyed by (slot, sequence); create-or-update, re-sent on a slow keepalive |
| `HookDestroy` | the owner to all, or the host for a leaver | that hook is gone |
| `HookAnchorCommit` | a client to the host | the anchored hook's own save record, chunked |
| `HookAnchored` | the host to all | an anchored hook exists, as the same record |
| `HookRetrieve` | a client to the host (op 0); the host to all (op 1) | an anchored hook's save key: a client's pickup of it; or that it is gone, and whose pickup it was |
| `FishingIntent` | client to host | Rod action and bounded aim segment; never relayed |
| `FishingState` | host to all | Owner slot, cast sequence, line length, float and hook poses, bait and caught-prop identity |
| `FishingDestroy` | host to all | Owner slot and cast sequence to retire |

The fishing messages use the reliable Default lane. Intent is client-authored; state and destroy
are host-authored.

## Late join

A hook its thrower still owns reaches a joiner on its keepalive. An anchored hook is a save actor
of the host's and arrives with the save, and the game's own load re-resolves both of its attach
keys in the joiner's world, and its pickup goes through the host like any other copy's. A joining
client receives active fishing casts directly from the host at world-ready; casts that ended
earlier have no replay entry. The remaining deployables that are not built reach a joiner only
through the save.

## Known limits

| Limit | Evidence |
|---|---|
| The nail gun, wall builder, timed explosives and physgun are not synced; a nail or a wall placed by one peer reaches the others only through the save at their next join | `[V]` no lane under `coop/props` catches them |
| Fishing reflection names and member layouts are resolved from the loaded game classes. A game update that changes them leaves fishing sync inactive until its profile is updated | `[RD]` `ue_wrap/actors/fishing_rod` |
| A caught actor is visible only when its class is already covered by the existing host spawn watcher or another world-actor lane; event-only catch classes have no fishing-specific mirror | `[?]` `coop/items/fishing_sync` |
| The scroll hook depends on the game's `playerHandMouseWheel` parameter name and rod `Up`/`Down` functions; the in-game input path still needs a two-peer confirmation | `[?]` `coop/items/fishing_sync` |
| A hook whose save key the wire cannot carry (over 31 characters), or that has none, is not taken on a client: the press is refused there. The lane's hooks carry 23; the game's own keys and the level's hook were not measured | `[?]` `coop/items/hook_retrieve` |
| A client's hook into the ATV ties the host's ATV against the client's puppet; whether the ATV lane's corrector carries that pull back to the client's copy is not measured | `[?]` `coop/items/hook_constraint` ties any keyed actor the bite resolves; `coop/interactables/atv_sync` corrects rather than parks |

## Code map

| Concept | Files |
|---|---|
| the owner's stream, the mirrors and the brain park | `coop/items/hook_sync` |
| the anchor handoff | `coop/items/hook_anchor` |
| the tie, host-only | `coop/items/hook_constraint` |
| the props a tie claims for the driven-prop channel | `coop/items/hook_prop_claim` |
| an anchored hook taken back with the use key | `coop/items/hook_retrieve` |
| fishing intents, host casts and client line mirrors | `coop/items/fishing_sync`, `ue_wrap/actors/fishing_rod` |
| fishing wire declarations and event dispatch | `src/votv-coop/include/coop/net/protocol.h`, `src/votv-coop/src/coop/dispatch/event_dispatch_intent.cpp`, `src/votv-coop/src/coop/dispatch/event_dispatch_state.cpp` |
| fishing session install and late-join replay | `src/votv-coop/src/coop/session/subsystems.cpp`, `src/votv-coop/src/coop/session/connect_replay.cpp` |