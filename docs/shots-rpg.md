# The FunGun RPG

The RPG and the rapid RPG are FunGun launchers whose rocket the firing player steers with its aim point. Both are row 5
of the shots lane (`coop/shots`). The rocket and the aim point are the firing peer's; the host judges the shot and its
blast (`coop/shots/rpg_sync`, `coop/net/session_rpg`, `coop/net/rpg_pose_receive`, `coop/shots/shot_judge`). The
copies a watcher sees are held in `coop/shots/shot_copies`.

## The flight

- **The rocket:** the firing peer sends each rocket's world position and rotation (`RpgPose`, a stream batched by
  shooter, two groups of 32 rows). The host takes a client's poses against the judged shot and passes them on; every
  watcher moves an inert copy of the rocket. `[V]` `rpg_guidance_drill` flight: the watcher's copy flew as the rocket did,
  and its laser moved and went off. A blast decision or a retirement ends the copy. `[RD]`
- **A lost ending:** poses come 60 times a second while a rocket flies, so a copy that none has reached for 5 s ends.
  A later pose of a rocket still flying makes one again. `[RD]`
- **The launch:** the launch cue keeps the rocket's spawn place even when its rotation cannot be read; the copy then
  faces the shot, and a sampled pose faces the rocket's forward. `[V]` (rotation)
- **A joiner** during a flight, and a peer that was more than 400 m from the launch, is sent each rocket's current pose
  as a reliable shot cue (`RPG_REPLAY`), and its copy starts there. `[RD]`; a replay among newer and older poses never
  sets the copy back `[V]` (replay_order).
- **The aim point:** the hand-held launcher's aim particle crosses with its visibility (visible, hidden in game and
  active) and its world point, and each watcher shows it on its mirror of the shooter's launcher. A watcher writes the
  mirrored laser only when it changes: a moved point, the 1 s lease starting or ending, or a new hand mirror. The
  mirror's tick is off, so nothing else moves its particle; a failed write keeps its point and is tried again after
  1 s. `[V]` (`rpg_hardening_drill` aim_dirty, aim_flags)

## A copy that fails

A copy is turned off once, at its spawn. Its flags are checked again only after a move fails, and the move is tried
once more. A copy that still does not move ends, and that rocket's poses make no new copy for 1 s. `[V]` (copy_flags,
backoff) A watcher without the RPG class looks for it at most once a second. `[RD]`

## The host's bounds

- **Speed:** the host allows 5000 cm/s for the time since it judged the shot, plus round-trip and retransmit time and
  500 cm of slack, and 5000 cm/s from the last pose it took, for the time since, plus round-trip time, 250 ms and the
  same slack. It refuses each pose past either distance and counts the rocket once per cause, apart from refused
  shots `[V]` (pose_step). `[?]` the firing client measured a peak of 5000 cm/s with each launcher in the explosion drill's
  `request_rocket` and `request_rocket_rapid`, and those arms fail on a peak above the row's speed.
- **The laser:** a client's laser point is held to 10000 cm (the launcher's own look trace) plus 500 cm from the
  puppet's eye, and beyond 300 cm to the puppet's aim. A refused point goes on as laser off and is counted. `[V]`
  (laser_reach: slot 1's points 150 m out and behind it refused, its true one taken)
- **The registry:** its 64 entries evict the oldest ordinary shot or shot with a blast request `[V]` (registry_capacity).
  When every entry is a flying rocket or an open sticky bomb it refuses the new one and counts it; a refused rocket
  retires at once, so watchers end its copy. A rocket also retires when its actor is gone without a blast request.
  `[RD]`
- **The rapid RPG's** request rate is capped `[RD]`, and refused envelopes are counted per rocket `[V]` (envelope).

The RPG's mode switch (`rpgMode`) is a hand sound ([world-sounds.md](world-sounds.md)).

The drills: `rpg_guidance_drill` (a flight and its red) and `rpg_hardening_drill` (capacity, replay, recovery, aim,
rotation, malformed and envelope faults, each with its red under `rpg_hardening_red`).
