# Fuel machines

## Purpose

The machines a gas can fuels and a button starts, each with its fuel and its on/off in its own record and a tick that
burns the fuel, so each ran on every copy for itself; the host's copy is now the machine, and a client's pour and press
are asked of it. The woodchipper is in [devices.md](devices.md); the base's own generator (`generator_C`, no fuel) is the
power grid's, there too.

## The portable generator

`prop_generatorP_C` keeps its fuel and `isActive` in its record; a can fills it (`gascanFuel`, or one lying in its fuel box;
both end in `fuelup`), action 8 runs `tryActivate`, `activateOutlets` powers its two sockets and runs at every on/off
change, and its tick burns `fuel` by the frame's seconds over 40 while it runs. Each copy ran its own, so a client's pour or
start never reached the host (Trello #50) `[V]`.

Now (`coop/interactables/generator_sync`, the client's gate `generator_gate`, the engine access `ue_wrap/actors/generator_portable`):

- **The client** pours as the game wrote it, on its copy, and asks the host for what its copy gained (`GeneratorIntent`); its
  press and a can lying in the fuel box are refused at the script gate, and the press is asked as the state wanted. Its copy
  keeps its own tick: every copy burns from the same fuel and the same switch on its own world's time step, so no stream
  of fuel is owed it, and each event below restores it.
- **The host** queues a sender's intents at a bounded rate and judges them: the key and class, a living sender in reach (it
  waits while the host has no body for the sender), and for a pour the can in the hand or carried, and the room in the tank.
  What bounds the pour is what the host holds of the can. A can carried by the grab is a prop the host has its own copy of, and
  a pour is bounded by that copy's `amount` (which trails a drain or a refill the client's own game made, until the prop record
  follows) and lowers it by what the tank took. A can in the hand is paid from the host's count of its key (see What an item
  holds, below): the room in the tank first, then what the count pays, and the holder's copy is set to the count when the pour
  paid less than it reported. A pour on a held can whose count has not arrived waits for it, five seconds at most, one per
  player, and is then refused and given back to the can in the hand. The sender's copy of the target shows the held pour's fuel
  until the host answers `[?]`; the target's own state corrects it at the refusal.
  A refusal is answered to its sender with the
  host's state, which sets its copy back (MTA answers every failed vehicle request, `CGame.cpp:3042`).
- **The host's changes are announced, not read**: `activateOutlets` (a press, the burn's switch-off at fuel 0, the
  begin-play) and `fuelup` (a player's pour, a can in the fuel box) are watched at the script gate and send the generator's
  state to every client when they run (`GeneratorState`). A running generator's state is sent again at each edge of the host's
  world time step (its sleep speeding the world up, and its end), because the burn runs on the world's own step and a
  client's world stays at 1. Nothing is read or resent on a timer. The class's own save record is not carried by the generic
  prop record (`DeclareClassOwnedElsewhere`): this lane judges the fuel and the switch.
- **A joiner** is sent every generator's state at its ready edge, which carries what changed after its world was cut.
- **A state for a generator the copy has not bound yet** is held, the newest per key, and applied when the prop lane resolves
  the key.

`[?]` The drill `generator_drill=1` (`coop/dev/generator_drill`; the host's own count of each intent done or refused,
`generator_sync::ReadForDrill`, decides each leg): a client's pour of a plain can in its hand rises the host's fuel once by the
pour (g1), its press is refused on its copy and the host's generator runs (g2), a pour from a big can it carries by the grab is
taken (g3), and a joiner reads the host's switch, changed after its world was cut, from the join's state (g4); `rig: VERDICT
generator`. Its reds are the host's `generator_judge_off` (g1), `generator_carried_bound_off` (g3b, a pour from a carried can the host has drained), `gascan_exact_class` (g3b) and `generator_join_off` (g4).

A gas can is any class of the can's line (`prop_gascan_C` and its big, full, mini and funny cans, which the game's own
fuelling casts take), in the hotbar hand or carried by the grab, as a big can is: the generator's, the woodchipper's and the
ATV's judges ask both through one check (`hand_item::SenderHasGasCan`: `HeldClassIsA` or `remote_prop::CarriesClassA`); the row
`gascan_exact_class` turns all three back to the plain can in the hand alone. Before it a client's pour from a carried big can
was refused as "no gas can in the hand".

## What an item holds

A gas can's fuel, a cement bag's units and a concrete bucket's units belong to the holder's own game, and the profile that
reaches the host says what the holder's can holds. The host counts them itself (`coop/items/item_contents`), per player and
per item, by the item's `key` (every prop carries one; it survives the put-away and the take-out, where the class and the
name tell two cans apart no better than any other can). The counted classes are the plain, mini, big and big full gas cans, the
cement bag and the concrete bucket; a class with its own tank (the funny can) is out of the table.

An entry starts where the host saw the number: a take of a world prop the host judged, or a take from a container whose record
the host holds (observed), else from the holder's profile, bounded by the class's maximum (claimed). A key that is live in the
host's world, or owned by another player, seeds nothing, and an entry that stands is never overwritten by a later profile. A
claimed entry is replaced by the host's number the first time a take of that key is observed. The count is spent by the host's
judges: a pour from a held can pays from the entry, so what the generator, the woodchipper or the ATV takes is never more than the
can held; a mix or a transfer spends the held bag's entry whole or not at all. A pour on a held item with no entry yet waits for
the count for five seconds, one per player; past it the pour is refused and given back to the can in the hand.

A drop writes the entry into the host's copy of the prop, and the entry ends at the drop record's answer (or the drop lane's own
deadline), and its number stays as a tombstone, so a claim of that key that follows is counted from it; a take the host observes always overrides a tombstone or a claimed entry. The content of a counted prop is the host's by two paths. In every record a client sends the content field is the host's (a field claim, descendants of the class included): the host keeps its own number, applies the rest of the record and sends the sender its own row. The record the host awaits from a dropper is the dropped prop's whole state and is exempt from that keep, so the drop gate refuses it whole when its number differs from the ledger's entry (the class maximum is a ceiling when there is no entry), and the
sender's copy is set right by the host's row. A drop of a key another player owns is refused. The holder is told the host's number when a
spend paid less than it reported, when a seed bounded a claim, at a take the host observed, and again at its world-ready edge (`ItemContentState`). The stored
profile is rewritten to the host's numbers where its bytes leave the store, in the file cut with the world save and in what a
returning player is handed (`player_profile_store::SetAmender`). `[?]` not yet proved on the rig.

Residual, said: an item the host never saw (a craft, a buy, a reward) is the holder's claim up to its class's maximum, since the
host cannot know better; from its first profile on, it is the host's count. At a join the host's own bytes come first: the profile
the store holds, amended, is what the joiner is handed, and its absent keys seed from those bytes as observed, so the joiner's
later profiles find entries; only a player the store never held is counted from its own claim. A pour into a target no judge counts
leaves the entry where it stood.

Lifetime: an entry stays per player across a leave and the end of a session (the stored profile persists, and a rejoin must find
it), and ends at a world change, at its item's drop, or when a take the host observes replaces it. An entry whose key is absent
from the player's arriving profile (the held item's key aside) becomes a tombstone: it keeps its number and leaves the live cap of
256, at most 256 per player are kept, a player's oldest dropped first; a claim of that key later is counted from the tombstone, so omitting an item from
a profile and bringing it back resets nothing. A pour that waits for a count is dropped, unanswered, when its sender or the
session goes.

MTA takes the client's reported ammo once the weapon type matches (`CPlayerPuresyncPacket.cpp:268-272`; its weapon slot is an
index, `CPed.cpp:349-356`). Source's server owns the count (`basecombatcharacter.cpp:3000` clamps the ammo given,
`basecombatweapon_shared.cpp:2336` takes the shots from the clip). The count here follows Source's shape, because a held item's
contents are spent on world targets the host owns.
