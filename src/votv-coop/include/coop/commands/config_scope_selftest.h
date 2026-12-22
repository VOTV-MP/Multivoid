// coop/commands/config_scope_selftest.h -- the boot selftest of the config registry's bounds. The compiler checks each
// row's declared scope against its flags (config_registry_annotations.cpp); what it cannot check is whether a bound NAMES something:
// a Key bound names a Server or Host row, a Node bound a permission node the live command registry declares, and every
// other bound says its reason. It lives here because it reads both the config registry and the command registry's nodes
// (coop/config includes nothing from coop/commands, so the check cannot sit in config's own selftest).

#pragma once

namespace coop::commands {

// Once per process, posted to the game thread, which owns the command registry. Logs `config_scope selftest: N/N PASS`,
// or one `config_scope selftest FAIL: <case>` per failure and `config_scope selftest: FAIL (M/N)`. The cases include
// bounds that must be refused, so a check that accepts anything fails here.
void RunConfigScopeSelftest();

}  // namespace coop::commands
