// coop/player_data/data_home.h -- where each of the mod's settings, bans and rights lives this run: the
// player data folder, or the mod's folder when the data folder cannot take it. Settled once, on the boot
// thread before the first setting is read, and constant for the process; every builder of such a path asks
// here. The taking over of an older install's files is coop/player_data/adoption.h.

#pragma once

#include "coop/player_data/adoption.h"

#include <string>

namespace coop::data_home {

// Once. `modDir` "" takes nothing over. `binding` is this PC's (coop/net/machine_id.h). `judgeSeals` false is a
// drill's red arm: SealRuleOf then judges nothing.
void Settle(const std::wstring& modDir, const std::wstring& dataDir, HashFn hash, const std::string& binding,
            bool judgeSeals = true);

// Any thread. Nowhere before Settle.
Home Of(const std::wstring& unit);

// `folder\unit` by Of, "" when the unit has no home. Any thread.
std::wstring PathOf(const std::wstring& unit);

// What the rights of the server folder `unit` are judged by (adoption's SealRuleIn). Judges nothing before
// Settle. Any thread.
home_seal::Rule SealRuleOf(const std::wstring& unit);

// The two folders the answers name: the mod's and the data folder, "" when there is none. Any thread.
std::wstring ModFolder();
std::wstring DataFolder();

// What is still to be told or asked. Any thread.
Pending ToTell();

// The player closed the notice about `unit`. Any thread.
void MarkTold(const std::wstring& unit);

// The player's answer about what is gone from the data folder (adoption's Answer). False when it could not
// be kept. Any thread.
bool AnswerGone(bool take);

}  // namespace coop::data_home
