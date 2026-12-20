// ui/pause_players/pause_players_code.h -- the join code as the Players page's status line takes it: the states it can be in and
// the view the page stores. Types only; the status line (pause_players_status.cpp) is where they are used.

#pragma once

#include <cstdint>
#include <string>

namespace ui::pause_players {

// The host's join code, as the status line shows it. The page stores one value and applies it at each build and open; a
// session end clears it. The page's Install hands every change of coop::host_code to SetJoinCode. No character of a code is ever
// logged: the page logs state names only.
enum class CodeState : uint8_t { Empty, Getting, ServicesOff, Unreachable, Unsupported, Insecure, Code, Refused };
struct JoinCodeView {
    CodeState   state = CodeState::Empty;
    std::string code;                  // the code's characters, for state Code
    std::string refusedWord;           // the master's word of its refusal, for state Refused
    bool        untilGameEnds = false; // the code works until this game ends (online services are off)
    bool        renewBusy = false;     // a New code is in flight: its button takes no click
    void      (*renew)() = nullptr;    // New code is offered only when this is set
    void      (*retry)() = nullptr;    // Retry is offered, beside a state's sentence, only when this is set
};

}  // namespace ui::pause_players
