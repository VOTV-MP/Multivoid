# Props in motion with no hand on them

A prop nobody holds can still move: a hook pulls it, a broom pushes it, a body walks into it, it is born falling, or a hand
lets go of it. This page is how the host streams such a prop to rest. The holding, throwing and dropping that precede it are
in [props.md](props.md), and how a copy moves between two poses in [motion.md](motion.md).

## The set of driven props

A prop nobody is holding can still be in motion: a hook's constraint pulls it along behind the player, an anchored
hook ties it to something that moves, and after the hook lets go it slides until it rests. The held-prop stream never
sees it, since that stream is sourced from the player's grab slot alone, so the host keeps a set of the props the
hooks on its machine are tied to -- its own, the anchored ones it adopted, its mirrors of the clients' hooks, and the
save's and the level's own -- fed by the hook lane rather than by a per-frame walk, and streams each one's pose while
it moves (`coop/props/prop_drive_host`). Every hook's constraint exists on the host and nowhere else
([deployables.md](deployables.md)), so this one set is every prop any hook can move. A broom's push is the set's
second feeder: every stroke is the host's ([piles.md](piles.md)), and each prop a stroke pushes coasts under the
stream until it rests, while a prop a verb already holds stays that verb's (`coop/items/broom_push`). The prop the
base trasher throws once a second is caught at the same seam and coasts the same way, under the coast cap; the clump
the trasher spawns in the same run is a birth and is not taken there [?]. The trash a
stroke knocks out of a dispenser pile coasts too, from its spawn: the host catches the finish of each spawn the pile's
own `broomed` body makes, and the streams open after the tick's spawns are named, so each has its id by then. The
third feeder is the host's own births: a prop it spawns simulating -- a spawn-menu barrel in mid-air, a forage drop, a
prop built from a client's intent -- coasts from its birth until it rests, since every peer would otherwise simulate
its own fall and the copies came to rest apart; at most 32 props (`prop_drive_rules::kMaxCoasting`) coast at once, and
a burst past that falls locally, the refusals counted in a line (`prop_drive_host::CoastCapReached`). The fourth is a
let-go: a prop a hand releases without a throw, a client's or the host's own, coasts on the host from the release
until it rests, under the same cap (`prop_drive_host::CoastLetGo`). A fire extinguisher's runaway thrust is the host's
as well: a client's copy is refused its own and asks the host when it takes damage, and the host claims one that
goes off for as long as it thrusts (`coop/props/fireext_thrust_sync`). The host also says each thrust to every peer
(`FireExtState` op 0: when it begins, twice a second with its charge while it runs, and when it ends, and to a
joiner), so a client sees the flight with the thrust's particles and sound and the copy's charge. A prop a
player's body walks into is the fifth, and the player who bumps it syncs it, as MTA's push does: a client's push is a
claim (`PropSyncReason::BodyPush`) the host judges like a throw's election, so its copy streams and every other copy
is driven, while the host's own body makes the host coast a prop no row streams, under the same cap, and a client's
claim takes such a coasting row over; a claim the host refuses is answered with the host's pose, so the client's copy
parks where the host's prop stands. A puppet keeps its capsule's physics shape on the peer that shows it, so a prop that leans on a player rests on the puppet on every peer; the push itself is read from the pusher's own body on its own peer only. A claim costs the host no pose read, so the cap never refuses it,
and a client's rows of a push meet the throw's step test and cost trust, never display. Each peer reads the props
within a runner's second of its own player's body (11.5 m, the nearest 64) ten times a second, and takes a move of over 3 cm that is
more sideways than down, with a body within 1.5 m, for a push, unless a hand, a vehicle someone drives or a row
already has the prop (`coop/props/body_push`). It is a poll, under the rule's exception that nothing announces the
change: with a box dropped on the pushed woodchipper as a known hit and its body's hit-notify flag read on,
ReceiveHit counted 0 on the prop and on both pawns (an event its class does not implement never reaches the
dispatch hook), the prop's own hit handler counted 0 (the game binds it to the hit event only while its own
distance-sleep flag is set, never beside a player), OnComponentHit is a multicast no seam of ours sees and NotifyHit is
native `[V]` (the body-push drill's HITS lines, on both peers). A coast that rests while a peer is joining needs no
resend: the joiner's snapshot is cut after the rest and carries it `[V]` (the coast drill's join arm: the joiner's copy
rests within 1 cm of the host's with no End sent to it). A push or a runaway thrust in flight when a peer joins is the
same stream, which every drive row of the prop joins the peer to, so nothing more is owed `[?]` until a join arm reads
it. A prop that a pushed prop knocks has no verb of its own and is not streamed. A prop a physics constraint ties to a
driven one is the sixth feeder: a partner that the constraint drags. When a prop gets a row, or a hand (the host's, or a
client's at its first pose) takes it, every keyed prop a constraint ties to it, transitively, through bodies that
simulate physics (props, cord and wire segments, a hook), gets a coasting row of its own (`CoastCause::Joined`,
`coop/props/prop_drive_join`); a tie to a body that does not simulate (a frozen prop, a wall, a device) ends the walk.
The row ends by the rest rule when its body sleeps and its leader is in no hand. The ties are the engine's own
`SetConstrainedComponents` calls, caught at the native seam from boot (`coop/props/constraint_ties`). A member past the
join cap (the cap less the let-go and push reserve) waits, and is opened when a slot frees or when its body sleeps, so
its rest pose still travels the row End; a tied pair moved with no cause at all is not covered `[?]`: every arm of the
constraint-join drill moves its pair by a hand, so none reads that case. A prop that hangs is the seventh feeder
(`coop/props/hung_props`): one a player fixed with the game's `lockObject`, which drops the held prop and puts its body to
sleep, or one a pin or nail holds. The release's flags say the body was let go asleep, so every copy sleeps at that pose
instead of falling; a prop just nailed, and every hanging prop when a joiner's world is up, gets a coasting row whose End
puts the copies to sleep at the host's pose. One whose body wakes by itself (its nail is pulled, a thing hits it) is followed
until it sleeps again: the host reads the props that hang at 4 Hz while a guest is connected, since the engine announces no
wake of these bodies. A save record applied to a resting prop leaves it at rest: the game's own
load switches the body's simulation on, which wakes it, so `ue_wrap/actors/save_record` puts it back to sleep `[V]`. A nail's
link on a joiner's copy wakes both its ends the same way, so `coop/building/building_nail` puts back the ends that rested `[V]`. Every later correction of a copy's resting place is logged with its distance as
`[PROP-CORRECT]`, each one and a 30 s summary (`coop/props/prop_wire_parity`). On the first pose a receiver takes the
copy and follows the stream the way a held prop and a carried trash clump are followed -- the delayed interpolation,
frozen at the last pose across a gap. A client's copy whose root is a static mesh that simulates, with no Character
attached and itself attached to nothing, is locked on its body's six axes and goes on simulating, so a hand takes it as
it takes a free prop; the lock is made anew after each pose written (`coop/props/copy_lock`). Any other copy, and every
copy on the host, is parked, its mesh no longer simulating (`coop/props/prop_park`) `[?]`. A reliable end edge carries
the final pose, the host's physics flags and the velocity once the prop has rested or a hand has taken it, and closes
the stream's generation so a pose still in flight cannot take the prop again (`coop/props/prop_drive_stream`). An end
that carries no velocity leaves the copy asleep at its pose, on the host after a client's row as on every receiver, so
no second simulation settles it a centimetre away `[?]` until the body-push drill's rest compare reads it. The host ends
its own coast once the body has stood still for half a second and is asleep. A still body that is awake also ends once a
player stands beside it: the local player's body or a puppet's within the push's 1.5 m of the prop, neither dead nor
lying as a ragdoll, on a prop the body push would take (`body_push::PlayerBeside`), with no constraint tying it, since a
cable can draw it on slowly. A figure against a prop may keep its body awake `[?]`, and under an open row nobody can push
it. A pried body, which may start to move later, and a woken computer part, which would be opened again at its next read,
wait for sleep (`CoastCause::Pried`, `Woken`) `[?]`. When a client's rest End is applied, the host opens its own coast row
on the prop, since a cable or a neighbour can move the host's copy on (`prop_drive_host::CoastAfterClientEnd`) `[?]`; it
ends by the same rule. A client that syncs a prop sends its End by that rule too, once no verb of its own has claimed the
prop for a quarter second: its body has stood still and is asleep, or is awake beside a player with no constraint tying it
(`prop_drive_host::EndsBesidePlayer`; a thrown prop waits for sleep) `[?]`. The end beside a player waits for the second
look in a row that finds that quarter second over, so that a claim renewed each tick is not taken for a gone one after a
stall `[?]`. The next move down of a prop so ended, as when the player leaves it, is taken as a push, once
(`body_push::MarkBeside`) `[?]`. The sleep is read from the engine's awake flag
for that one prop while its row is open (the engine's sleep notification is a multicast no seam of ours sees), and a body
still creeping past the send epsilons keeps streaming: no timer forces an End. The body-push
drill has the pusher step back 150 cm after each End before it marks the rest, so a prop is
not held awake by the pawn it was measured against; a dev row (`open_row_trace`, default off) says each open row's awake flag
and pose delta once a second. While the host's row is open on a body that stands still, the host says its pose again
once a second (`prop_drive_rules::kStillAgainMs`; an event's row every 5 s), since a pose is a datagram: one lost, or one that reached a client
still authoring the prop, would leave that client's copy to its own physics `[?]` until the parts' rest drill reads
it. A hand always wins: a claimed prop
somebody grabs leaves the set and rides the held-prop stream, and a receiver yields at once to its own player's grab,
which no stream from the host knows of yet, handing back what its park or lock took. A claim or a grant of this peer's does
the same: from there this peer authors the prop, the host's poses for it are skipped, and its drive here goes, the
generation still open for the host's End (`coop/props/prop_drive_stream`) `[?]`. A client whose first pose of a let-go row
finds a remote hand still holding the copy (the pose stream beat that hand's reliable release) keeps the yield pending on that
release and lifts it there, so the row takes the copy and its End applies where the host's did; an End that comes before the
release is the host's "taken by a hand" End and is dropped (`coop/props/prop_drive_stream`) `[V]` (the coast drill's let-go
arm with `letgo_release_delay_ms` 250: the yield was kept and lifted at the release and the copies rest within 1 cm; with
`letgo_unyield_off` too, the same arm fails with the copies 2.4 cm apart).

A world event that lifts props feeds the set too. The zero gravity event's script runs on the host alone: it gathers the
loose props around the base, switches their gravity off one by one and later back on. It takes them round one player: the
host's if it stands in the event's box, else the guest of the lowest slot that does (`coop/world/zero_gravity_camera`)
`[?]`. The host reads the gathered list at
the event's begin (`coop/world/zero_gravity`, at most 1024) and holds a claimed row for each prop until the event ends
(`CoastCause::Event`): a prop not up yet is lifted by those under it, one already down is hit by those that fall after
it, and a row that ended would leave its copy to the guest's own gravity. At the end the rows are let go and each ends
where its prop comes to rest. Those rows are not counted in the coasting cap, and a still one says its pose every 5 s
(`prop_drive_rules::kEventStillAgainMs`). The claim takes a prop from a guest that was dragging it; until the event ends
a guest cannot shove or hit such a prop, but can take one in the hand and throw it.

A prop a player rides (a sled, a swivel seat, a swing seat, or what they paddle from) and a prop their physgun holds are that
player's to sync while it lasts (`coop/props/ride_claim`, reasons `Ride` and `Tool`): the keys and the beam move their own
copy alone, and the body push does not see a seated player's. The host judges a `Tool` claim by the beam's 100 m, and only
while that player's hand has a physgun; any other claim by a hand's reach. `[V]` (`ride_drill`, two peers): the sled, both
seats, and a box lifted from 15 m and dropped, each within 15 cm of the guest's at rest. The paddle was not run.

A client also holds some copies at rest. After a resting End, and after a joiner's snapshot has put or found it at the
host's pose, each of the base computer's five loose parts ([base-computer.md](base-computer.md)) that passes the lock's
test keeps the lock at that pose for as long as it rests; every other prop is freed and put to sleep. The lock goes
ahead of whatever needs the body free: a hand, a park, this peer's claim, its hit on a prop no row moves, another lane's
write to the copy, the actor's end and the session's. A guest who walks into a held part does not move it. A hit the host
refuses (out of reach, too soon) opens no row, so the part it hit stays free on that guest's screen until the host's next
row for it ends.
A part that wakes on the host by itself, by a thing thrown at it or a support that leaves, gets a row of its own: while a
guest is connected the host reads its five parts four times a second, since nothing announces the wake
(`coop/props/part_wake`) `[V]` (`pc_parts_drill=woken`).
