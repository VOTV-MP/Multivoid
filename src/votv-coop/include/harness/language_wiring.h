// harness/language_wiring.h -- gives coop/language the surfaces that keep translated text and make it anew when the language
// changes. Each takes the change in its own file; this is the one list of them. A surface composed each time it is shown,
// or each tick, needs no line here. Boot glue.

#pragma once

namespace harness::language_wiring {

// Once, at boot, before coop::language_choice::Start.
void Install();

}  // namespace harness::language_wiring
