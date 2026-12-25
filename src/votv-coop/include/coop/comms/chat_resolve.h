// coop/comms/chat_resolve.h -- where a typed line goes: which channel of the table takes it, and what of it is said.
// The bar's label, its Enter and the drill ask this one function, so what the label says is what happens. Pure; any
// thread.

#pragma once

#include "coop/comms/chat_channels.h"

#include <cstdint>
#include <string_view>

namespace coop::chat_resolve {

struct Target {
    bool             command = false;  // the line starts with `/`
    uint16_t         channel = 0;      // the channel that takes it; 0 for a command
    std::string_view text;             // what is said there, a part of the caller's line
};

// Where `text` goes, written in the open tab `openTab` (a channel's id; the main channel's, or one the table lacks, is
// the main tab). `table` holds at least its main row.
//
// A line that starts with `/` is a command, in every tab. In another channel's tab the line goes to that channel as
// typed. In the main tab a channel's sign, after leading spaces and with something said behind it (a byte that is
// neither that sign nor a space), sends to that channel what follows the one sign, its leading spaces off; any other
// line goes to the main channel as typed.
Target Resolve(const coop::chat_channels::Table& table, std::string_view text, uint16_t openTab);

// The rules on made-up lines. Run at each session start; prints `chat-resolve selftest: ALL PASS (N checks)` or one
// `FAIL` line per failing case.
bool RunSelftest();

}  // namespace coop::chat_resolve
