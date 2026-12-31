# Smooth motion

## Purpose

What another player, a creature or a carried prop looks like on your screen between two network messages, and why a
faster screen shows finer steps of the same motion and not a faster one.

## Three clocks

| Clock | Pace | What runs on it |
|---|---|---|
| Sending | up to 60 times a second (`coop/net/session_config`, `sendHz`); some streams are slower | the newest poses leave on the net thread. Most streams are unreliable: a late or lost pose is not sent again. The drone, the roaches and the ATV are the exceptions, sent less often on the reliable channel |
| The session tick | at most 60 a second, whatever the frame rate (`harness/pump`, `PaceDue`) | messages are taken, judged and answered; things are born and destroyed |
| The shown frame | every frame the game draws | copies are moved to where they should be now |

On a frame that has no tick, `coop/session/frame_step` runs the moving steps alone: streamed props, creatures, world
actors, trash clumps, players' bodies, then what is in their hands; the name plates and ping marks move too. It takes no
message, sends nothing and creates nothing. Below 60 frames a second every frame is a tick.

## Time, not frames

No step says "move by this much per frame". Each one reads a wall clock and asks where the copy should be at this moment,
so 60, 120 or 240 frames a second cut the same path into more or fewer pieces, and a frame that took long is followed by
the right place and not by a backlog.

Two forms carry most of what moves:

| Form | Used for | How |
|---|---|---|
| The window (`coop/element/lerp_window`) | players' bodies, creatures, world actors, the dishes, the desk cursor | a new pose fixes the distance still to go, and it is covered evenly in a set time: 75 ms for players, creatures and world actors, 300 ms for the dishes, whose poses come about four times a second, and 25 to 80 ms for the cursor, after its own arrivals. A pose that arrives earlier starts a new window from wherever the copy is |
| The delayed ring (`coop/props/active_drive`) | props a player carries or drags, props the host drives, trash clumps | the last eight poses are kept, and the copy is shown two of its stream's intervals behind the newest, 35 to 200 ms, between the two poses round that moment. The interval is measured from the arrivals, so a slower stream gets a longer delay. A prop the host drives may get only a few poses a second: a gap up to a second after a moving pose is its stream's interval, not a stop, and the delay may reach 1 s; with more than 64 such copies moving, one is written only once it has moved 0.4 cm or turned 0.4 degrees |

The window is the shape of [MTA:SA](https://github.com/multitheftauto/mtasa-blue); showing a moment two intervals in the
past is what the Source engine does. Both cost a little lag; a body at a sprint is shown about 45 cm behind.

A turn in the ring is blended as a quaternion, so a prop turns the short way round. A place and a turn are written in one
call, since each write also moves everything attached to the actor.

## When poses jump or stop

| Case | What is shown |
|---|---|
| A pose far from the copy: over 10 m for a player or a creature (more for a fast one), 20 m or more for a world actor; for a prop, over 5 m from the last pose | the copy is set there at once, not slid across the map |
| No new pose | a body, a creature or a world actor reaches the last one and stands; it is not sent on ahead. A prop another player carried is let go to physics after half a second |
| Poses come back | the copy covers the gap in one window, or is set at once if the gap is large |

## What moves another way

- **An item in another player's hand** follows no stream of its own: it is placed from the shown body's eyes and aim, on
  every frame (`coop/player/hand_item_pose`).
- **The delivery drone** has a buffer of its own (`coop/interactables/drone_sync`): it is placed by the host's send
  times, its delay follows the link between 80 and 400 ms, and it goes on along its last motion for up to 120 ms.
- **The roaches** walk between the host's snapshots (`coop/creatures/roach_glide`), and one further than a walk away is
  set at its place.
- **The printer's heads and the desk's needles** are eased by their own lanes.
- **The ATV** runs its own physics on every machine and is steered toward the copy of the player who has it, or set there
  when it is too far off ([vehicles.md](vehicles.md)).

## Limits

- The drone, the roaches, the dishes, a vent someone crawls in, the printer's heads, the desk's cursor and needles move
  on the session tick, so at most 60 times a second on a faster screen.
- Another player's night eyes are set at each pose, four times a second, with nothing between.
- A window has a fixed length. On a connection whose delay changes much, players and creatures move less evenly than
  props do.
- Players and creatures are not predicted: when messages stop for a moment, a friend stands still and then catches up.

## How it is checked

A developer's probe (`coop/dev/tick_probe`) counts, during a walk or a carry, the frames on which a moving copy stood
still. Two switches, `frame_step_off` and `held_step_off`, turn off the step between ticks and the ring, and the probe must
fail with either. The drone's and the roaches' motion have drills of their own. A selftest at start checks the ring
(`coop/props/active_drive_selftest`).
