// coop/dev/erie_red.h -- [dev] the red arms of the living Erie's drill (the erie_red row), read by the product code they
// break: each removes one half, on the machine that has that half, and its arm must say FAIL. Never set in play.

#pragma once

#include <cstdint>

namespace coop::dev::erie_red {

enum class Red : uint8_t {
    Off,
    NoAsk,       // the client: a feed or a cut on the mirror asks nothing
    NoClaim,     // the client: the hit lane passes a living Erie by
    SwingBoth,   // the client: a press that cuts is not told apart from a swing
    NoSpend,     // the host: a spent hold feeds again
    NoHash,      // the host: the held item is not compared with the ask's hash
    NoTool,      // the host: a cut needs no knife
    Collect,     // the client: the pick-up and the collect run on the mirror
    NoHold,      // the host: a carried drag's handle gets no target
    NoThrow,     // the host: a throw of the carried drag only lets it go
    NoLetGo,     // the host: a carrier that fell keeps its drag
    NoLeave,     // the host: a carrier's leave ends no hold
    LateMark,    // the client: an Erie mirror is marked after its begin play
    NoAttached,  // the host: an effect on a component is not sent
    NoServe,     // the host: the feeder is not served to the Erie's turn
    NoPropMesh,  // the host: no PropMesh look is sent
    NoCarry,     // the client: the copy's carrying timeline is not started
    NoFlat,      // the host: a sound with no place is not sent
    NoMeshTurn,  // the host: the mesh's own yaw is not streamed
    LetGo,       // the client: a fed item does not leave the hand at the press
    NoBack,      // the client: an item the Erie did not eat is not given back
};

// Is `red` the row's value? The row is read once. Any thread.
bool Is(Red red);

}  // namespace coop::dev::erie_red
