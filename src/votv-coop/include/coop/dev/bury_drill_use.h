// coop/dev/bury_drill_use.h -- the use half of the bury drill (coop/dev/bury_drill): the bury and pile_fill arms. The CLIENT walks
// up to a mound of the host's with the director (never a teleport), since a mound stands only on ground the dig takes, and says so; the HOST
// then digs a hole with the game's own spawn beside that mound, within the client's reach, and spawns the arm's item 150 to 250 cm from
// where the client stands; the client walks to the item with the director, takes it with the game's own hold the way a player gets one
// (a pile by the use key), and, for the bury arm, waits for its hand lane's announce (only a prop_C has one), walks back to its stand, and
// uses it on that hole the game's own way. Game thread. A bound only says INVALID. The client's half is coop/dev/bury_drill_use.cpp, the
// host's coop/dev/bury_drill_use_host.cpp.

#pragma once

#include <cstdint>

#include "ue_wrap/core/types.h"

namespace coop::dev::bury_drill_use {

enum class Mode : uint8_t { Bury, PileFill, ShovelFill };

// pile_fill   a chipType 9 chip pile the host spawns 150 to 250 cm from the client's stand, clear of every hole. The client walks to it with the
//             director, takes it with the game's own use key (a looked-at pile and the use input event: its intercept asks the host for the
//             grab), waits for the carry toggle the host's grant sets, walks back to its stand carrying the clump, turns to the hole and
//             throws with the game's own fire input. PASS when the hole has ended on both peers, by the host's overlap of the thrown clump.
//             Red bury_trash_throw_refuse (host): the host denies the throw; the host marks it and the client says FAIL with the hole standing.
//             A throw that misses ends neither and the arm's bound says INVALID.

// shovel_fill the host digs a hole beside the mound; the client takes a shovel, stands past the hole from the mound, faces the yaw
//             that puts the swing's landing (its measured throw falling to the hole, to the left) on the hole's centre, digs 40 to 70 cm ahead
//             and swings: the thrown dirt must end the hole. PASS at its end; INVALID at once when the dig took no ground or the host
//             refused it, and at the ball's end with the hole standing. Red bury_throw_ask_off: no ball, and a far Dig ask's answer FAILs.

// bury: a paper (an ordinary world prop the hole's filterItems lets through), taken as the other arms' items are, used on the hole. The
// host's burial (the copy, the grab mound, buryItem) crosses as the prop lane's and a MoundRow, and bury_drill's own pulled arm continues:
// the client reports its prop copy hidden, the host digs the mound up with the game's own spawn, and the client's verdict is the copy shown
// with its collision on at the mound's end.

// CLIENT, every net-pump tick with one of the arms on.
void TickClient(Mode mode, uint64_t nowMs);

// Where the client stands: the mound it walked up to (the director, never a teleport) and its own place there. The client leaves it as a
// peer_signal mark once its walk has arrived; the host reads it and digs.
struct Stand {
    ue_wrap::FVector mound{};
    ue_wrap::FVector player{};
};

// CLIENT: leaves the mark for the host. Game thread.
void MarkStand(const Stand& st);

// HOST: the client's mark, when it has left one since this peer's drill began. False when none is there or it does not parse.
bool ReadStand(Stand& out);

// HOST: a hole of the game's own spawn beside the client's mound, at the first point of two rings (150 and 250 cm, eight bearings each) where
// the dig's own ground trace takes the ground within 200 cm of the mound's height and the point is within the client's reach of its place.
// Null when none did. The two bury arms' hole, and the hostile use arm's near hole.
void* StageNear(const Stand& st);

// HOST: the same beside one of the host's other mounds at least 18 m from the client's (the nearest six are tried), with no reach test: a
// hole the client cannot reach. The hostile use arm's far hole.
bool StageFar(const Stand& st);

// HOST, every drill poll of every use arm once its hole stands: spawns the item the client takes into its hand, on ground the dig takes
// 150 to 250 cm from the client's stand and more than 300 cm from every living hole (a paper for the bury arm, a chip pile for pile_fill), and,
// once the prop lane has given it an element id, marks that id for the client, which walks to it with the director and takes it with the
// game's own hold. Wait: not yet (the client's mark, the id); Offered: the id is marked; NoSpot: no point of the rings took the item (the log
// says what refused each point); Lost: the class does not resolve, the item did not spawn, or it is gone before it was named (the log says which).
enum class HostItem : uint8_t { Wait, Offered, NoSpot, Lost };
HostItem HostOfferItem(Mode mode);

// The session ended: both halves start over.
void OnDisconnect();

}  // namespace coop::dev::bury_drill_use
