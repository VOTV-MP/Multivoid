// coop/dev/server_skin_red.h -- [dev] the switches the drill of the server's skin turns, as the product code reads them:
// each breaks or holds one part of coop/server_skins. All are off unless a drill sets one; with none set an ask costs one
// atomic read.

#pragma once

#include <cstdint>

namespace coop::dev::server_skin_red {

enum class Arm : uint8_t {
    ListAdult,     // the host gives out an adult file too
    SkipMark,      // a guest takes a file that says it is an adult one
    ServeLibrary,  // the host answers for every ready file of its folder, not the worn one alone
    AskOwnFolder,  // another player's body asks the viewer's own folder for the skin
    UnnamedRow,    // a guest names no file of a row to the fetch, so the window has no skin to list
    IgnoreWalk,    // the host says its list is whole without having judged its pick
    HoldServe,     // hold: the host's file is never ready to be sent
    HoldWalk,      // hold: the host does not judge its pick
};

void Set(Arm arm, bool on);  // any thread
bool Is(Arm arm);            // any thread

}  // namespace coop::dev::server_skin_red
