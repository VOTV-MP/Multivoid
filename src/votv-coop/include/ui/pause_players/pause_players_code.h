// ui/pause_players/pause_players_code.h -- the join code as the Players page's status line takes it: the states it can be in and
// the view the page stores. Types only; the status line (pause_players_status.cpp) is where they are used.

#pragma once

#include <cstdint>
#include <string>

namespace ui::pause_players {

// The host's join code, as the status line shows it. The page stores one value and applies it at each build and open; a
// session end clears it. Nothing in this package calls SetJoinCode: the join-code lane's client does. No character of a code
// is ever logged: the page logs state names only.
enum class CodeState : uint8_t { Empty, Getting, ServicesOff, Unreachable, Unsupported, Code };
struct JoinCodeView {
    CodeState   state = CodeState::Empty;
    std::string code;                  // the code's characters, for state Code
    bool        untilGameEnds = false; // the code works until this game ends (online services are off)
    void      (*renew)() = nullptr;    // New code is offered only when this is set
};

}  // namespace ui::pause_players
