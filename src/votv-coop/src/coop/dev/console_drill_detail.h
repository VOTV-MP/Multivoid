// coop/dev/console_drill_detail.h -- what console_drill.cpp and its three parts share: the words over the drill marker,
// the checks with the red arms each can show, the host's judging, and each part's two sides.
//
// A token is a word in the top byte, the sender's slot below it and a value in the low half. A part's Host runs every
// tick of its turn and ends with NextPart. Its Guest is handed one of the host's words with a step counter that starts
// at 0 for each word, and returns true once the word is done. A wait has no bound of its own: the host's step bound
// says INVALID.

#pragma once

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::console_drill::detail {

enum class Word : uint32_t {
    Ended = 1,    // host: the verdict is said
    Reds,         // guest, first: the red arms armed on it
    Stuck,        // guest: it cannot go on; the value is the word it was on
    BoxWalk,      // host to slot 1
    BoxShows,     // slot 1: which console its terminal shows after the walk
    PrintWatch,   // host to slot 2: turn the terminal to the console
    PrintWatching,
    PrintType,    // host to slot 1
    PrintRead,    // host to slot 2; the value is the typist's slot
    PrintMask,    // slot 2: what it read
    PrintLeave,   // host to slot 1
    PrintView,    // host to slot 1: type an own command, step to the other console and back
    PrintViewed,  // slot 1: whether the answer stands there still
    PrintMutedType,  // host to slot 1, muted: its lines, `time` last
    PrintTold,       // slot 1: how many refusals it was told of
    PrintMutedRead,  // host to slot 2
    PrintMutedSeen,  // slot 2: which of the drill's words, and sv.check's answer, stand on its terminal
    AlertBegin,   // host to both
    AlertReady,   // guest
    AlertBroken,  // host to both, sent behind the alert
    AlertLine,    // guest: how often the alert's line stands on its terminal
    AlertSiren,   // guest: whether its console rang
};

enum class Check : uint8_t { Box, PrintGuest, Mute, View, PrintHost, AlertLine, Siren, Count };

constexpr uint32_t kRedBox = 1, kRedPrint = 2, kRedAlert = 4, kRedCue = 8, kRedRing = 16, kRedView = 32, kRedMute = 64;
constexpr uint64_t kStepMs = 180000, kWalkStepMs = 540000;  // INVALID bounds of the host's steps

void Say(coop::net::Session& s, Word word, uint32_t value = 0);              // host: to both guests; guest: to the host
void SayTo(coop::net::Session& s, int slot, Word word, uint32_t value = 0);  // host only

// HOST: whether a guest's word is in, and taking it.
bool Have(Word word, uint8_t slot);
bool Take(Word word, uint8_t slot, uint32_t& value);

bool Armed(uint32_t red);
// HOST: the step now waited on, and its bound from here.
void Enter(const char* step, uint64_t boundMs = kStepMs);

// HOST: one answer of a check. False when it ended the run.
bool Judge(Check check, bool ok, const char* fmt, ...);
// HOST: every answer of a check is in. False when it ended the run: an armed red that no later check can show.
bool Close(Check check);
void Invalid(const char* fmt, ...);
void NextPart();

// GUEST: it cannot go on; the host says INVALID.
void Stuck(coop::net::Session& s, const char* why);

namespace box {
void Host(coop::net::Session& s);
bool Guest(coop::net::Session& s, Word word, uint32_t value, int& step);
void Reset();
}  // namespace box

namespace print {
void Host(coop::net::Session& s);
bool Guest(coop::net::Session& s, Word word, uint32_t value, int& step);
void Release();  // HOST: the drill's own mute is lifted, however the run ends
void Reset();
}  // namespace print

namespace alert {
void Host(coop::net::Session& s);
bool Guest(coop::net::Session& s, Word word, uint32_t value, int& step);
void Reset();
}  // namespace alert

}  // namespace coop::dev::console_drill::detail
