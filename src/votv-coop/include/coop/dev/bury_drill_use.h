// coop/dev/bury_drill_use.h -- the use half of the bury drill (coop/dev/bury_drill): the fill, fill_thrown and bury arms. The CLIENT walks
// up to a mound of the host's with the director (never a teleport), since a mound stands only on ground the dig takes, and says so; the HOST
// then digs a hole with the game's own spawn beside that mound, within the client's reach, and spawns the arm's item 150 to 250 cm from
// where the client stands; the client walks to the item with the director, takes it with the game's own hold the way a player gets one, waits
// for its hand lane's announce (only a prop_C has one: a clump has none, and the fill arm says INVALID for it), walks back to its stand, and
// uses it on that hole the game's own way. Game thread. A bound only says
// INVALID. The client's half is coop/dev/bury_drill_use.cpp, the host's coop/dev/bury_drill_use_host.cpp.

#pragma once

#include <cstdint>

#include "ue_wrap/core/types.h"

namespace coop::dev::bury_drill_use {

// The arms:
//   fill        a dirtball in the hand, the hole's own playerUsedOn (the call mainPlayer makes on what it looks at). The verb is asked of the
//               host (BuryAsk UseCarried, no record), which runs it with its own ball in the puppet's hand. At the hole's end the arm
//               asks the same of a hole the host never gave: its answer follows the host's Consumed on the ordered lane, and is the
//               point where the hand is judged. PASS when the dirtball is gone from the hand and the host said Consumed; FAIL when it
//               is still there, or no Consumed came. A refusal of the real use is INVALID, naming its reason (hand: no drive of the
//               client moves the ball on the host). Red bury_consumed_off: the host takes the ball and never answers.
//   fill_thrown a dirtball thrown into the hole copy with the game's own throwHoldingProp, the camera turned to the hole. The ball is a
//               host prop (HostOfferItem) that the client walks to and takes with the game's own hold, never a carry-only item. The client's
//               overlap is cancelled and asks the host (BuryAsk Fill) when the thrown ball is a host prop it mirrors; the host's own
//               overlap may fill it first. PASS when the hole's end applies, said with whether the ask was made. The hit is the client's
//               own overlap of the actor that left the hand; no overlap before the ball rests is INVALID (a missed throw). FAIL when the
//               ball overlapped here and the HOST says (a mark, HostWatchThrown) that its own copy of the ball rests beside the standing hole.
//               Red bury_fill_ask_off: no ask; the end by the host's own physics is INVALID (the red proves nothing), the host's mark is the FAIL.

enum class Mode : uint8_t { Fill, FillThrown, Bury, PileFill };

// pile_fill   a chipType 9 chip pile the host spawns 150 to 250 cm from the client's stand, clear of every hole. The client walks to it with the
//             director, takes it with the game's own use key (a looked-at pile and the use input event: its intercept asks the host for the
//             grab), waits for the carry toggle the host's grant sets, walks back to its stand carrying the clump, turns to the hole and
//             throws with the game's own fire input. PASS when the hole has ended on both peers, by the host's overlap of the thrown clump.
//             Red bury_trash_throw_refuse (host): the host denies the throw; the host marks it and the client says FAIL with the hole standing.
//             A throw that misses ends neither and the arm's bound says INVALID.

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
// Null when none did. The three bury arms' hole, and the hostile use arm's near hole.
// The fill_thrown arm watches the hole returned.
void* StageNear(const Stand& st);

// HOST: the same beside one of the host's other mounds at least 18 m from the client's (the nearest six are tried), with no reach test: a
// hole the client cannot reach. The hostile use arm's far hole.
bool StageFar(const Stand& st);

// HOST, every drill poll of the fill_thrown arm once its hole stands: after the client's throw mark, the host's own dirtball nearest the hole
// (not the puppet's hand display) at rest for eight polls with `hole` still standing leaves the mark the client FAILs on. True once the mark is
// left or `hole` (null: it ended) is gone, so the host has nothing more to say.
bool HostWatchThrown(void* hole);

// HOST, every drill poll of every use arm once its hole stands: spawns the item the client takes into its hand, on ground the dig takes
// 150 to 250 cm from the client's stand and more than 300 cm from every living hole (a dirtball for the fills, a paper for the bury arm), and,
// once the prop lane has given it an element id, marks that id for the client, which walks to it with the director and takes it with the
// game's own hold. Wait: not yet (the client's mark, the id); Offered: the id is marked; NoSpot: no point of the rings took the item (the log
// says what refused each point); Lost: the class does not resolve, the item did not spawn, or it is gone before it was named (the log says which).
enum class HostItem : uint8_t { Wait, Offered, NoSpot, Lost };
HostItem HostOfferItem(Mode mode);

// The session ended: both halves start over.
void OnDisconnect();

}  // namespace coop::dev::bury_drill_use
