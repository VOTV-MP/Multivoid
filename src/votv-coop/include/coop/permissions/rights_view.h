// coop/permissions/rights_view.h -- what the host's page shows of one player's rights and how it asks to change them:
// for each told line of the rights table (coop/permissions/rights_lines.h) the answer in force, the player's own entry
// and the answer without it; which word a press writes; and which reply line is said when the store does not read as
// asked. Engine-free: no ue_wrap include, no logging, time is a parameter.

#pragma once

#include "coop/permissions/grants_core.h"
#include "coop/permissions/model.h"
#include "coop/permissions/rights_lines.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace coop::permissions::rights_view {

struct State {
    bool inForce = false;
    grants::OwnAnswer own = grants::OwnAnswer::Unset;  // his own permanent entry bound to no context
    bool without = false;                              // the answer if that entry were not there
};

// By the rights table's index. The cheats line's place stays empty: it is no node check (coop/cheats/cheat_rights).
using Lines = std::array<State, std::size(rights::kLines)>;

// The answers for the player `id` under `subject` at `now`, the player not being the host.
Lines Read(const Model& model, std::string_view id, const ContextSet& subject, int64_t now);

// The word of `mv user <who> rights <line> <word>` that turns a line over: `default` when the answer without the
// player's own entry is already the wanted one, so a yes or a no is written only when the press needs it.
const char* PressWord(bool inForce, bool without);

// Of a rights command's reply lines, those that are neither "Done:", "No change." nor the "Rights of" summary: a
// refusal, or what still decides otherwise. OtherReply is the last of them, OtherReplies all of them, one a line; both
// empty when there is none.
std::string_view OtherReply(const std::vector<std::string>& replies);
std::string OtherReplies(const std::vector<std::string>& replies);

}  // namespace coop::permissions::rights_view
