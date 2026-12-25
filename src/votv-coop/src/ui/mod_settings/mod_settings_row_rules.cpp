// ui/mod_settings/mod_settings_row_rules.cpp -- see mod_settings_row_rules.h.

#include "mod_settings_row_rules.h"

#include "mod_settings_cheats.h"
#include "mod_settings_nameplates.h"
#include "mod_settings_part.h"

namespace ui::mod_settings::detail::row_rules {
namespace {

// Asked in this order: the first rule that answers for a row wins.
bool State(const Entry& e, RowState& out) { return cheats_row::State(e, out) || nameplates::ElementState(e, out); }

}  // namespace

void Register() { part::RegisterState(&State); }

}  // namespace ui::mod_settings::detail::row_rules
