# Scope

What Multivoid synchronises between peers, and what it deliberately does not. This is principle 5
in practice: anything not listed here is not synced, and a new item is classified against the rules
at the bottom before a line of code is written for it. When a decision changes, its row changes, in
the commit that ships the change.

## Synced

| System | What is synced | Who owns it |
|---|---|---|
| Players | position and pose, the ragdoll and faint display state, health, food and sleep as fractions, the held item, skins, nameplate visibility, nickname colour; a zombie or fossil hound hit on a peer delivered to that peer `[RD]`; death runs natively and the level travel is refused so the world survives | each peer computes its own vitals and death; the host delivers those hits; every other creature's hit lands by the peer's own copy |
| Chat and the event feed | text chat; join, leave and error lines | the host decides who hears a chat line; each machine surfaces its own transport errors |
| Voice | 3D positional voice | each peer |
| Master server and browser | the listing of the host's game, the update check, signaling for NAT traversal | the host, for each session; the master is external infrastructure |
| Physics props | pickup, drag, throw and drop; per-grab authority; an identity that survives saves and rejoins; world-to-inventory and inventory-to-world transitions | the holder while held; the host owns everything at rest |
| Sleeping bags and mattresses | folded/deployed actor replacement; clients send the source id and interaction action, the host runs the Blueprint transition and authors the replacement | host ([props.md](props.md)) |
| Piles and trash | the whole collection loop: piles, clumps, carrying, depositing | the host |
| NPCs and creatures | pose, spawn and despawn, the kerfur prop-to-NPC cycle; enemies target every peer and a pursuit can switch targets between peers; creatures whose AI reads the local player are owned per peer and visible to all | the host, except the per-peer owned creatures |
| Doors, lights and devices | doors, light switches and light groups, keypads, power panels, power cords and their socket links, the garage, appliances, locker lids, windows, grime, the wind turbine, containers and their contents, the delivery drone, shop orders, the coin gun and the shared balance | the host holds the state; a client sends an intent that the host performs; a cord's link is the host's, and a client reports the plug its player made |
| The laptop's cameras | the camera picked last on the base's laptop is lit for everybody, and a camera turned, zoomed or renamed there is so for everybody ([laptop-cameras.md](laptop-cameras.md)) `[?]` | the host; the player at the PC reports what they did |
| The cremator (`cremator_C`, keyed `actor_save_C`) | its lever run (`isActive`) crosses keyed; a client's handle press is a request the host judges; a player burning in it is hit by the host's machine and takes the hits on its own player; a client's copy of it collects nothing, and a client's press of its fuel valve is a request the host judges (the host pours) | the host: the machine is the host's |
| The signal workstation | the dish, pinging, signal catch, downloads, decoding, the playback deck, drives and racks, tapes, the physical modules, the laptop and its floppies, the meadow signal database, the signal-server simulation and the notices it produces | one authority per axis: the pressing peer authors inputs, the host runs every simulation |
| World state | the clock, the sky, weather and lightning, fireflies, ambient spawners, the story and scheduled events, the base alarm, emails, the daily task, world props that change over time | the host; clients mirror and never roll their own randomness |
| Saves | the joiner boots from the host's world; the host is the only peer that saves | the host |
| Vehicles | the ATV: a peer that is not driving runs the vehicle's physics natively and is steered toward the driver's pose; its condition travels; vitals, configuration and the act-as-host intents are in scope and not all built | the driver authors the pose; the host the rest |
| Sleep, damage and hazards | sleep state, hazard damage, the resulting vitals | the host for shared effects; each peer for its own vitals |
| Local dev grants | which local dev features (the free camera, the position readout, the object labels) each client may use | the host decides per player; the client's own dev switch shows them |
| FunGun RPG and rapid RPG | rocket position and rotation throughout flight and the RMB aim point `[V]` | the firing peer simulates the rocket and aim point; the host judges the shot and blast. Both launchers reached [5000 cm/s](shots-rpg.md) `[?]` |
| An admin's orders on a player | one stat of one player set, an effect given or taken, a player's whole table and effects read | the owner applies and answers; the host's stored profile follows the owner's own |

## Not synced

| What | Why |
|---|---|
| Inventory contents: slot order, stack counts, what is in a pocket | per-peer and private; the UI stays responsive and each player's kit is their own. The world-side effect of a pickup or drop is synced |
| Unreal's built-in replication | the game's Blueprints are single-player; enabling it means editing assets, which the mod never does |
| Outdoor lamp posts | driven by the shared day and night cycle on every machine; they toggle in lockstep without traffic |
| Custom content paks and asset replication | a peer without a player's skin pak sees that player's backup skin, a shipped one, by design. The files that cross are the host's custom pictures, the models it prints on the 3D printer and the skin file the host wears unless it is an adult one, to a client that said yes; a printed object and the printing mesh of the printer there show the model, and the host's body shows the skin. Nothing is downloaded from another client and nothing is uploaded to the host [?] |
| Anti-cheat | the host is trusted and is the admin; every bound and sanity check applies to clients only |
| The cremator's fuel and its pour: the fuel the machine makes (`gasAmount`, which the info gauge reads), the valve (`pouring`), the nozzle and the gas can it fills | the host's: each is told as the machine's own functions run (`CrematorFuel`), the can it fills is its own record, and a client's valve press is an ask the host judges |
| The cremator's fireballs and the Erie plush banging | stay the host's local acts |
| Hint toasts, tutorial tips, the per-viewer HUD | local to the machine; the HUD reads shared state, it is not itself replicated |
| A bite of a food in another player's hand | the holder's own: its count reaches the others with the food's condition, and its hunger and effects stay the holder's. A world food has one author, the host ([props.md](props.md)) |

## Rules for classifying a new item

1. **Replicate authoritative state; re-derive the rest.** Animation, physics and rendering are
   computed by each machine's own engine from the streamed state.
2. **The whole map syncs.** There is no area-of-interest culling; bandwidth is gated by whether an
   entity is active, never by distance.
3. **The host rolls shared-world randomness.** A client never rolls a shared outcome.
4. **A client acts by intent.** A discrete, persistent, shared-world change made by a client is an
   intent the host performs, and the intent names what, never what it costs.
5. **Every lane answers the late join.** A peer that joins mid-event, mid-download or mid-drive
   sees the current state; a lane is not done until that answer exists.
6. **Per-peer things stay per-peer.** Own vitals, own inventory, own view.
7. **Sixteen players is today's ceiling; the host's limit (`net.max_players`: 2, 4, 8 or 16, default 4) is what a session
   seats, and about a hundred active entities is the scale everything was sized for.** Measured with load peers
   (dev-only clients with no game behind them) up to all 16 seats: a host at 16 seated a real client with 6 load
   peers and a real client with 14, each world-ready after the join replay, and at a limit of 2 a third
   player is refused with `MV-H21` naming the limit. A real 16-player session has not been played.
