// coop/commands/config_scope_selftest.cpp -- see coop/commands/config_scope_selftest.h.

#include "coop/commands/config_scope_selftest.h"

#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/command_sync.h"
#include "coop/config/config_registry.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <atomic>

namespace coop::commands {

namespace {

namespace reg_ns = coop::config_registry;

// Whether a bound names something real. A Key bound is the key of a Server or Host row (a host deciding what it lists
// is the host's to decide, so a Host row may bound a player's row); a Node bound is a node the LIVE command registry
// declares (the built-ins, the gameplay nodes and every command's node); the rest have a reason, which is text.
bool BoundHolds(const reg_ns::RowBound& b, const Registry& nodes) {
    if (!b.text || !*b.text) return false;
    switch (b.kind) {
        case reg_ns::BoundKind::Key: {
            const reg_ns::Row* row = reg_ns::FindRow(b.text);
            reg_ns::RowScope scope = reg_ns::RowScope::Dev;
            return row && reg_ns::ScopeOf(row, scope) &&
                   (scope == reg_ns::RowScope::Server || scope == reg_ns::RowScope::Host);
        }
        case reg_ns::BoundKind::Node:
            return nodes.FindNode(b.text) != nullptr;
        case reg_ns::BoundKind::Validated:
        case reg_ns::BoundKind::Pending:
        case reg_ns::BoundKind::Unbounded:
            return true;
    }
    return false;
}

bool Run() {
    int pass = 0, total = 0;
    const auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("config_scope selftest FAIL: %s", what);
    };

    // The production registry, whole: Commands() returns only after the built-ins, the moderation, settings and /mv
    // commands have all registered (command_sync.cpp, RegistryHolder).
    const Registry& nodes = coop::command_sync::Commands();

    // Every Player row's bound holds, and no other row has one.
    size_t count = 0;
    const reg_ns::Row* rows = reg_ns::Rows(count);
    bool allScoped = true;
    bool strayBound = false;
    for (size_t i = 0; i < count; ++i) {
        reg_ns::RowScope scope = reg_ns::RowScope::Dev;
        if (!reg_ns::ScopeOf(&rows[i], scope)) { allScoped = false; continue; }
        const reg_ns::RowBound* bound = reg_ns::BoundOf(&rows[i]);
        if (scope == reg_ns::RowScope::Player) {
            check(bound && BoundHolds(*bound, nodes), rows[i].key);
        } else if (bound) {
            strayBound = true;
        }
    }
    check(allScoped, "every row of the table has a scope");
    check(!strayBound, "no row but a Player row has a bound");

    // The check itself: a bound that names nothing is refused, one that names something is taken.
    using reg_ns::BoundKind;
    check(BoundHolds({BoundKind::Key, "net.list_names"}, nodes), "control: a Host row's key bounds");
    check(BoundHolds({BoundKind::Key, "world.backrooms"}, nodes), "control: a Server row's key bounds");
    check(BoundHolds({BoundKind::Node, "multivoid.printer.use"}, nodes), "control: a declared node bounds");
    check(BoundHolds({BoundKind::Node, "multivoid.kick"}, nodes), "control: a command's node bounds");
    check(!BoundHolds({BoundKind::Key, "voice.volume"}, nodes), "control: a Machine row's key does not bound");
    check(!BoundHolds({BoundKind::Key, "net.nick"}, nodes), "control: a Player row's key does not bound");
    check(!BoundHolds({BoundKind::Key, "no.such.key"}, nodes), "control: an unknown key does not bound");
    check(!BoundHolds({BoundKind::Node, "multivoid.no.such.node"}, nodes), "control: an undeclared node does not bound");
    check(!BoundHolds({BoundKind::Pending, ""}, nodes), "control: a bound with empty text is refused");
    check(!BoundHolds({BoundKind::Unbounded, nullptr}, nodes), "control: a bound with no text is refused");

    if (pass == total) {
        UE_LOGI("config_scope selftest: %d/%d PASS", pass, total);
        return true;
    }
    UE_LOGE("config_scope selftest: FAIL (%d/%d)", pass, total);
    return false;
}

}  // namespace

void RunConfigScopeSelftest() {
    // The session starts on the timeline thread and Commands() is the game thread's, so the run is posted; the latch
    // keeps a second session start from queueing a second one.
    static std::atomic<bool> queued{false};
    if (queued.exchange(true, std::memory_order_relaxed)) return;
    ue_wrap::game_thread::Post([] { (void)Run(); });
}

}  // namespace coop::commands
