// coop/dev/light_string_drill_detail.h -- [dev] what a peer of the strings of lights' drill does: its strings, its items,
// its hand and the guest's commands (light_string_drill_peer.cpp), for the steps in light_string_drill.cpp. Src-local.

#pragma once

#include "ue_wrap/core/types.h"

#include <string>
#include <vector>

namespace coop::dev::light_string_drill::peer {

inline constexpr char kSep = ';';   // parts a list of keys: a save key has none

void* Me();
std::vector<std::string> Keys();                  // this world's finished strings, sorted. Game thread
std::string Joined(const std::vector<std::string>& keys);
void* Find(const std::string& key);               // Game thread
// The string as this world has it: whether it has no light, then its points. Empty when there is none. Any thread.
std::string Look(const std::string& key);
bool SameLook(const std::string& a, const std::string& b);
int Items(bool noLight);                          // this player's inventory records of the item's class. Game thread

// `n` points 50 cm apart, beside `by`. Game thread.
std::vector<ue_wrap::FVector> Line(void* by, int n);
// A string hung with the item in this player's hand, by a new hold and the clicks' own bodies. A guest's hand is
// announced before the first click. The key of what hung, or empty with `why`. Any thread but the game's.
std::string Hang(bool noLight, bool guest, void* by, int points, std::string& why);
bool Press(const std::string& key);               // the game's own take. Any thread but the game's
bool Settle();                                    // nothing of this peer's waits to be sent or applied

std::string RunCommand(int n, const std::string& command);   // the guest's turns

}  // namespace coop::dev::light_string_drill::peer
