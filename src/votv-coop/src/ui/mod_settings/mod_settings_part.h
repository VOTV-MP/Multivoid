// ui/mod_settings/mod_settings_part.h -- the hooks a section that adds more than rows to the settings table registers, so the
// shared layer (the table, the section builder, the stage and the state pass) names no section. A private header of ui/mod_settings (src tree). Game thread.
//
// The Nameplates section fills the table once, from the module on top of the folder (mod_settings_watch) at its install. With no
// part registered every call is a no-op.

#pragma once

#include "mod_settings_detail.h"

#include <cstddef>

namespace ui::mod_settings::detail::part {

struct Hooks {
    bool (*afterRow)(size_t index, void* settings, void* body, const char** why) = nullptr;   // row `index` was just made
    bool (*endSection)(int section, void* settings, void* body, const char** why) = nullptr;  // `section` is filled
    void (*filled)() = nullptr;                    // every row's widget was set from the config (or the stage was dropped)
    void (*staged)(size_t index) = nullptr;        // a row was staged
    void (*unmade)() = nullptr;                    // the sections were dropped
    // A state pass begins (`shows` null): what it reads once it keeps until the end. It ends: `shows` says, by section, whether
    // one of the table's rows is shown, and a section whose own extra row is shown sets its entry, so its area stays.
    void (*pass)(bool* shows) = nullptr;
    void (*relabel)() = nullptr;                   // the mod's language changed: the part's own words are written again
};

inline Hooks g_hooks;

inline void Register(const Hooks& h) { g_hooks = h; }

// The state of a row whose rule is not its scope's, false for any other row: the list of mod_settings_row_rules.cpp, which names
// the rows' own modules, registered by the module on top as the part's hooks are.
using StateFn = bool (*)(const Entry& e, RowState& out);
inline StateFn g_state = nullptr;
inline void RegisterState(StateFn state) { g_state = state; }

inline bool AfterRow(size_t index, void* settings, void* body, const char** why) {
    return !g_hooks.afterRow || g_hooks.afterRow(index, settings, body, why);
}
inline bool EndSection(int section, void* settings, void* body, const char** why) {
    return !g_hooks.endSection || g_hooks.endSection(section, settings, body, why);
}
inline void Filled() {
    if (g_hooks.filled) g_hooks.filled();
}
inline void Staged(size_t index) {
    if (g_hooks.staged) g_hooks.staged(index);
}
inline bool State(const Entry& e, RowState& out) { return g_state && g_state(e, out); }
inline void PassBegins() {
    if (g_hooks.pass) g_hooks.pass(nullptr);
}
inline void PassEnds(bool* shows) {
    if (g_hooks.pass) g_hooks.pass(shows);
}
inline void Unmade() {
    if (g_hooks.unmade) g_hooks.unmade();
}
inline void Relabel() {
    if (g_hooks.relabel) g_hooks.relabel();
}

}  // namespace ui::mod_settings::detail::part
