# The story's scenes

## Purpose

What the base does once, for a scare or for the story, when somebody sets it off: the fridge that knocks, the skeleton in the
chair, the skull ritual, the blood skeleton, the footsteps that walk alone and the Rozital ship. In each the host's run is the
one, and every player sees it. The events that come by the calendar are in [events-and-weather.md](events-and-weather.md).

## The basement fridge and the skeleton chair

The basement fridge (`fridgeGlow_C`) rolls its own knocks on each machine: past day 14 its `timer_3knock` may run
`startKnocking` once a session (three knocks with a world camera shake each, then the figure), and its
`timer_removeObscurity` may run `knockObscurity` (a quieter knock). A client refuses both timers; the host's fridge is the
one, and `coop/world/fridge_knock_sync` sends a knock that started (`knocked` set: EventCue 133; `knockamount` spent: 134,
its volume and pitch), which the client plays on its own fridge. A joiner whose world-ready finds the host's fridge
mid-knock (`knocking` set) is sent 133 and runs the knock from its start; the quiet knock is one sound with no state that
stands, so a joiner is sent none `[?]`. The centre chair's skeleton (`triggerBase_skeleChair_C::runTrigger`, a level box
touched once) is the host's too (`coop/world/skele_chair_sync`, EventCue 141): a client's own run is refused, the host's run
is sent at the trigger's place and run once on each client unless a skeleton already sits there, and a joiner is sent it
while the host's skeleton stands. The skeleton is a plain actor the game does not save, so the cue is its only carrier
`[?]`. The drill is `coop/dev/event_cue_drill` (arms `fridge`, `fridge_quiet`, `skeleton`, `join_fridge`, `join_skeleton`;
red: the client's `event_cue_send_off`); its rig proof is owed `[?]`.

## The skull ritual

The skull ritual (`skullzone_C`, its zone counting the simulating `prop_sskull` in its sphere) is the host's
(`coop/world/skullzone_sync`, EventCue 204 its activation, 205 its portal, 206 its `succIn`, 207 the end of its void
timeline): a client's zone tick, `Activate`, `bhole`, `succIn`, timeline finish and every fall into the portal but its own
player's are cancelled, and the host's edges run the zone's own on each client. The skulls in its sphere are held as
`Activate` holds them, after the portal its tick only damps, and on 207 it gives the running event back and is destroyed,
bearing nothing: the host's reward crosses as a prop. The portal, its sound, the achievement and the fall are each player's
own, and the host's zone does not end a guest's body that falls. A joiner is sent the activation and the portal the host's
zone has reached, read off the zone. The host's skulls' spiral crosses as their poses. Drill: `coop/dev/skullzone_drill`
(`host`, `client`, `join`; reds `skullzone_off`, `skullzone_join_off`); its `host` arm passes on the rig `[V]`.

## The blood skeleton, the steppers and the Rozital ship

Three level objects wait for one call each: the desk's save of a certain signal runs `trigger_bloodSkeleton_C`, which leaves
a skeleton's blood on the floor; a level box runs a `stepper_C`, footsteps on a path; a refiner's completion runs the
Rozital ship (`roz_anim_C`), which winds up and, when a player comes into its sphere, attacks and vanishes. The host runs
the desk and the refiner, and its boxes see a client's puppet, so the host's run is the one
(`coop/world/story_trigger_sync`): it is sent at the object's place, a stepper named by the first point of its walk's path
(`EventCue` 200 the blood, 201 a stepper, 202 the ship's trigger, 203 its sphere), a client's own run is refused, and the
cue runs the client's own object, unless the blood stands or the ship is gone there. A joiner is sent the blood while it
stands (its save brings it, and the level places the trigger again), and the ship wound up, attacking or gone; a stepper's
walk under way is not sent. When the ship shows itself after its wind-up is still each machine's own reading of the hour and
of who stands in its box `[RD]`. The drill is `coop/dev/story_trigger_drill`, which passes on the rig `[V]`.
