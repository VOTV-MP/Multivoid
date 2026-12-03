# Light and hot plate switches

A lamp's, a wall light's, a spotlight's, the beacon's and the hot plate's switch are the host's on every peer, with the
hot plate's heat level, and a client's press of one is asked of the host. The identity, birth and drop of the props
themselves are on [props.md](props.md).

## What the game does

The desk lamp (`prop_deskLamp_C`), the floor lamp (`prop_floorlamp_C`), the wall lights (`prop_lightIntWall1_C`, and
`prop_lightIntWall2_C`, which inherits it) and the hot plate (`prop_cookingPad_C`) flip their own `active` from their
radial action or their right click and run `upd`, which shows the light, the glow or the heat for `active` and the
cord's power together; the cord's plug and unplug run `upd` too, and a wall light also flips on a wire's pass. The hot
plate's switch is its action 8, and its action 5 steps its heat level `power` from 0 to 4 and runs `upd`; its tick cooks
the food on it while it is powered and on. The spotlight's head (`prop_spotlightHead_C`) flips `active` in
`toggleLight` and runs `upd`; the tripod spotlight (`prop_spotlight_C`) is a prop of its own that carries its head as a
child actor, its `lighhead`, which names the tripod back as its `tripod`, and its menu's "use" ends in the head's
`toggleLight`. The beacon (`prop_beacon_C`) sets `isActive` through `open`, which its action and its right click both
call and which also lights its radar point. No lane carried any of these, so each peer's press was its own.

## How it works

Every one of those bodies ends in `upd` or `open`, which the script-body gate watches by name, class-declared, at their
end (`coop/props/prop_switch_sync`). The host keeps the last state it sent per prop and sends each change
(`PropSwitchState`): the prop's element id, or a tripod head's tripod's with the head flag, whether it is on, and the
hot plate's level. A client's press is refused where it enters (the action menu's function, the lamps' right click, the
head's `toggleLight`, the beacon's `open`) and asked of the host (`PropSwitchIntent`), so nothing of it runs on the
copy until the host's state comes back; two presses before it asks for the next state each. The host queues a sender's
asks (8 at most, 4 a second) and judges each with the intent authority: the player is not dead, the prop's element is
live, and the sender's body, once it has taken a pose, is within the use trace's 2 m of the prop's bounds plus the
allowance for a lagging pose. It then switches its own copy through the prop's own body (the fields written and `upd`
run, or `open(condition)`), whose end sends the state to every client. A refused ask, or one for the state the host
already has or whose body changed nothing (the beacon's `open` while it animates), is answered with the host's state to
the asker alone wherever the prop resolves. A client takes a state through the same body, and holds the newest state per
prop whose copy is not bound yet, or whose body did nothing, until it is taken. The desk lamp's, floor lamp's, wall
lights', spotlight head's, tripod's and beacon's save records carry the switch too, at the first bool of their own
level; the lane declares that bit as its own, so a client's record intent never writes it on the host (the rest of
each record, the desk lamp's neck aim and the tripod's angle, is the record lane's). The hot plate's record carries
no switch. The shape is MTA's: the server judges a
client's change to a synced element and sends the authoritative value back to the source when it refuses.

## Who owns what

| State | Owner | How it crosses |
|---|---|---|
| a lamp's, wall light's, spotlight's, beacon's or hot plate's switch, and the plate's heat level | the host | each change sent; a client's press is a request the host judges |
| the cord's power under it | the cord lane | each peer's `upd` reads its own cord's plug, which the cord lane carries |
| the food cooked on a hot plate | the host | its own food lane; the host's plate is on when any peer switched it on |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `PropSwitchState` | the host to all, or a joiner or a refused asker alone | the prop's id (a tripod's, for its head), whether it is on, the plate's heat level |
| `PropSwitchIntent` | a client to the host | the same, as the press would leave the prop |

## Late join

At a joiner's ready edge the host sends every switched prop's state to that slot, apart from the prop's own birth: the
hot plate's switch is in no save record, and a lamp's record is applied at the prop lane's pace. One whose copy is not
bound yet is held by element id, the newest per prop, up to 4096, until its bind; a state past that is dropped, said and
counted.

## Measured

Nothing is measured on this tree yet `[?]`. A drill (`harness/autotest/autotest_switch`, the row `switch_drill`) has the
client press seven props the host dropped, judges that the host's copy changed once and both copies read alike, has a
client far from a lamp forge an ask the host must refuse and answer, has a rejoined client read the cast the host
switched on after the cut of its world, and has a client publish its lamp's record switched on, which must leave the
host's lamp off.

## Known limits

The press's own sound plays on the presser's machine alone. The salt lamp's action is a lick, not a light; the UV light,
the neon sign and the motion light have no switch of their own and follow their cord.

## Code map

| Concept | Files |
|---|---|
| the switches | `coop/props/prop_switch_sync` |
