# Sitting on a chair

## Purpose

A sit on a chair, a sofa or any prop with a sit box is the player's own game's act. This page is about how the other
players see it, and how one seat takes one player. The rest of what a peer sees of a player is on [players.md](players.md).

## How it works

The host files who sits on which seat of which prop, a seat being one of its sit boxes (`coop/player/chair_seat`). Each player's
own sit and stand are read as the game runs them; a client asks, and a sit on a taken seat, on a prop in another's hand or out
of reach is undone with a line that says why. Every other peer hangs the body on its own copy of the prop, as on an ATV
(`puppet_seat`), and a prop another player takes in hand stands its sitter up. `[V]` `chair_drill`: two players each saw
the other on a cushion of its own, a taken cushion and a sofa 30 m off were refused, and a sofa taken in hand let its
sitter go. A copy bound later takes its body then. `[?]`

The host judges a client's sits at a hand's pace: past it the newest one waits for its turn and the older ones are dropped,
and a stand withdraws the one that waits. A host with nobody connected has its own seat filed without judging. `[V]`
`chair_drill`: ten asks in one tick ended on the newest. The withdrawal, and the seat a host keeps when its last guest
leaves, are `[?]`.

## Who owns what

| State | Owner | Shape |
|---|---|---|
| who sits on which seat | the host | a prop's element id and one of its boxes; a client's sit is an ask the host judges `[V]` |
| the player's own sit and stand | that player's game | read as the game runs them |

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `ChairSeatAsk`, `ChairSeatState` | a client to the host; the host to all | a player's seat on a prop, or its stand; the host's refusal goes to the sitter alone |

## Late join

A joining peer is sent every taken seat when its world is up, ahead of the props, and a seat waits for the joiner's copy of
its prop. A seat the host took while it was alone is among them `[V]`.

## How to check it

The drill is `coop/dev/chair_drill` (`chair_drill=on` on the host and slot 1; the host lays the sofas), and the host
says `rig: VERDICT chair`. Its reds are the row `chair_red`, words joined by `+`.
How a sitter looks from the side on each kind of chair, nobody has judged `[?]`.

## Code map

| Concept | Files |
|---|---|
| a seat on a chair | `coop/player/chair_seat`, `coop/player/puppet_seat`, `ue_wrap/devices/sit_box`, `coop/dev/chair_drill` |
