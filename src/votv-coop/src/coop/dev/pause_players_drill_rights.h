// coop/dev/pause_players_drill_rights.h -- what the two files of the rights arm share: the lobby chat lines the three peers
// sequence themselves on, the slots they sit in, and the guests' scripts. See coop/dev/pause_players_drill.h. Game thread only.

#pragma once

#include "pause_players_drill_detail.h"

namespace coop::dev::pause_players_drill::detail {

constexpr int kHelperSlot = 1;
constexpr int kOtherSlot = 2;  // the second guest, who is acted on

// No save can hold one of these, and none is part of another.
constexpr const char* kLeftOver = "[PPR] left over";  // the helper held a right from a run that died
constexpr const char* kCleared = "[PPR] cleared";
constexpr const char* kHelperClean = "[PPR] helper clean";
constexpr const char* kOtherIn = "[PPR] guest in";
constexpr const char* kKickGiven = "[PPR] kick given";
constexpr const char* kKickTold = "[PPR] told kick";
constexpr const char* kBringGiven = "[PPR] bring given";
constexpr const char* kBringTold = "[PPR] told bring";
constexpr const char* kCremateGiven = "[PPR] cremate given";
constexpr const char* kCremateTold = "[PPR] told cremate";
constexpr const char* kBringSent = "[PPR] bring sent";
constexpr const char* kBroughtOk = "[PPR] brought ok";
constexpr const char* kBurned = "[PPR] burned and back";
constexpr const char* kKicked = "[PPR] kicked and back";
constexpr const char* kPrintTaken = "[PPR] print taken";
constexpr const char* kPrintTold = "[PPR] told print";
constexpr const char* kRunGiven = "[PPR] run given";
constexpr const char* kRunTold = "[PPR] told run";
constexpr const char* kLeave = "[PPR] leave and return";
constexpr const char* kReturned = "[PPR] returned";
constexpr const char* kTakenBack = "[PPR] taken back";
constexpr const char* kBackTold = "[PPR] told back";
constexpr const char* kForge = "[PPR] forge now";
constexpr const char* kForgeRefused = "[PPR] forged refused";
constexpr const char* kGo = "[PPR] go for good";

// The script of the guest in `slot`; empty for any other slot.
Script RightsGuestScript(int slot);

}  // namespace coop::dev::pause_players_drill::detail
