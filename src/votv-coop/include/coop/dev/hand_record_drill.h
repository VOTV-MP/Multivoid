// coop/dev/hand_record_drill.h -- [dev] a held item's own record reaches the other players' mirrors of that hand
// (coop/player/hand_record_sync). hand_record_drill=can|hand|joiner|forge|hostile|keyless|oversize|bounds|nonfinite|box|display|park on
// both peers; the host says the one verdict `rig: VERDICT hand-record`. can: the client opens a can, eats, drops it, eats
// from it; the host's copy carries each state; then it picks it up and drops it again, and both copies must carry the state
// it was dropped with (the adoption's reader: the host publishing for that Key meanwhile is the FAIL). hand: the client
// opens and eats twice, then empties its hand; the host's mirror shows each state once its record has settled. joiner: the
// host holds an opened can before the client joins; the client's mirror shows it at the snapshot and its copy goes when
// the host empties its hand. forge, hostile, keyless, oversize, bounds, nonfinite: a forged record (another class, a class
// that resolves to none, no key, over the ceiling, a string past the bounds, a NaN) is refused at its counted line; a
// record of the client stored after it is the FAIL. box: a held order box's record (its classes[] names its items) is
// stored. display: the host holds a floppy disc, whose loadData turns physics on; the client's mirror, read one drill tick
// after the record is written into it, must neither simulate physics nor collide. park: the client's record also names a prop
// class the host has not loaded; the host parks it, the drill loads the class, and the host finishes it on the first serve
// after the announce. Reds: hand_record_relay_off, hand_record_clear_off (joiner), can_adopt_off (can), hand_display_redo_off
// (the client, display), hand_record_park_red (the host, park). Nobody is moved: the item goes into the hand by the hold slot.

#pragma once

namespace coop::net { class Session; }

namespace coop::dev::hand_record_drill {

// Per frame. A latched read when the drill is off.
void Tick(coop::net::Session* session);

// Session end: the steps and the marks belong to one session.
void OnDisconnect();

}  // namespace coop::dev::hand_record_drill
