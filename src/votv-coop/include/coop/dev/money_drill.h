// coop/dev/money_drill.h -- [dev] what the host counts of a guest's money items (coop/items/money_counts). money_drill=<arm>
// on the host and client 1: slot 1 walks to the nearest ATM and runs its legs, the host stands what they need and judges
// each at its own event; the host says `rig: VERDICT money`. Bills: `small` the screen's cheapest, `work` the next, `big`
// the dearest; a "staged" one is written into the guest's hand, so the host never saw it. Run with guests' default rights.
//   ways     a  a staged big bill offered to the ATM is refused, the balance still (red money_counts_red=open: paid).
//            d  that bill dropped: the drop is refused, no prop is born.
//            b  a real small bill taken and put away, a staged big one offered: refused.
//            h  a real work bill dropped and taken back before the host's answer: it pays (red noback: refused).
//            i  a real work bill used on the ATM and put away at once: agreed, kept; a second offer pays
//               (red keep_reserved: refused).
//            c  a box with a real work bill lies in a shared backpack: slot 1 takes the box out, takes the box into its
//               hand, takes the bill out of it and uses it on the ATM: paid (red flat: refused).
//            k1 a staged world bill the host never heard of, grabbed, so announced: refused, no prop under its key.
//            k2 a real work bill set down untold and grabbed, so announced: born on the host and off the count (k2born);
//               taken again: counted again, through the heard end (k2taken); used on the ATM: paid.
//            e  the box of c, with a staged big bill put into it, is dropped: the host's copy holds no bill.
//            p  a real work bill put into a backpack: taken from the count.
//            s  a staged big bill put into it: refused, nothing filed.
//            t  a real work bill thrown into a basket: it goes in (a miss says INVALID).
//            j  the backpack, with its bill, put on: the bill it held pays.
//   restart  with the rig's rehost. Life 1: a staged big bill and a real small one are put away, the world is saved and
//            the host logs `[MONEY-DRILL] host life 1 DONE`. Life 2 (the host restarted from that save): the staged bill is
//            refused (g1, red nofield: paid) and the real one pays (g2).
// A step bound says INVALID only.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::money_drill {

// Registers the host's watch of accepted drops, once, when the row is set. Game thread.
void Install(coop::net::Session* session);

// Per frame. A latched read when the drill is off.
void Tick();

void OnDisconnect();

}  // namespace coop::dev::money_drill
