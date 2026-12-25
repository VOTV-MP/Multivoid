// coop/dev/pc_parts_drill.h -- [dev] the drill of the base computer's loose parts on two players: the case, keyboard, mouse,
// speaker and ZIP slot are the same props for both (coop/props/named_child), and a reset of the computer is the host's to perform
// (coop/interactables/laptop_parts_reset). Set pc_parts_drill on BOTH peers, one host and one client. run: keys and ids compared,
// both carry, throw and reset, the client's cut, sale, destroys and remover are refused (host reds: pc_parts_red=cut, =sale,
// =destroy, =remover), a reset with the mouse in the client's hand (red: copy_lock_off), a leave and a reset alone. held: the
// client takes the mouse while the host keeps the case. resets: the host moves the case, the client resets, eight times; without
// the lock it fails in some runs only, so it has no red. rest: put down, thrown and reset four times; the copies agree, and after
// a reset the guest's lock holds the five, no other prop. held and rest are red with copy_lock_off (client). late (smoke
// --client-after "pc-parts-drill: host staged"; no red: with =miss the unnamed part's row is refused): two parts moved before the
// join; the joiner compares 30 s after its world is up: none has drifted, each is under a row, in a hand or held at rest. woken:
// the host sets the resting keyboard moving by no hand; a row opens, copies agree (red: part_wake_off). pairs (menudrill
// --host-world; red pairs): switching the case and the slot keeps them. alone (menudrill --host-world): a host resets 16 times.
// gone (--client-after as late): a part the host ended before the join (client red untracked) or after it (host red gonequiet) is
// gone for the guest; one out of the big bin is a plain prop (host red binkey). Verdicts: `pc-parts-drill: <arm>
// PASS:|FAIL:|INVALID:` and `rig: VERDICT pc-parts`, ending at the first FAIL.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::pc_parts_drill {

// The marker door, when the row is set; one bool read when not.
void Install(coop::net::Session& session);

// Game thread, once per pump tick; a single bool read when off.
void Tick(coop::net::Session* session);

// A client's half starts over. The host's stays through the leave its own step asks for.
void OnDisconnect();

}  // namespace coop::dev::pc_parts_drill
