// coop/voice/toy_voice_words.h -- what the repeater toy's voice says to this machine's player: the hint of a press, of a
// refusal and of a recording's end, and the line of the toy's label. Game thread.
#pragma once
#include "coop/voice/toy_voice_table.h"
#include <string>

namespace coop::voice::toy::words {
void Refused(Reason why, const Entry& e);
// What one state of a toy did to this player's recording, or answered to their press (`pressed`, Op{} when it answers
// none); `presser` is the slot whose press made the state, or kNobody.
void Answered(Op pressed, uint8_t presser, const Entry& was, const Entry& now, Reason why);
// The label's line for a toy's entry; for an Empty one, over a recording of the game that only the host hears.
std::wstring Label(const Entry& e);
}  // namespace coop::voice::toy::words
