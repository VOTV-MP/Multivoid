// ui/mod_settings/mod_settings_row_rules.h -- the rows with a value whose state follows another row's choice or a rule of their
// own, in one list, which the state pass asks before the scope rule. A meter, a fact and the backup skin are asked before the list
// (mod_settings_state.cpp, StateOf). A private header of ui/mod_settings (src tree). Game thread.

#pragma once

namespace ui::mod_settings::detail::row_rules {

// The list goes into the shared layer's table (mod_settings_part.h), once, from the module on top at its install.
void Register();

}  // namespace ui::mod_settings::detail::row_rules
