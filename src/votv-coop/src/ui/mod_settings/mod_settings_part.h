// ui/mod_settings/mod_settings_part.h -- the hooks a section that adds more than rows to the settings table registers, so the
// shared layer (the section builder and the stage) names no section. A private header of ui/mod_settings (src tree). Game thread.
//
// The Nameplates section fills the table once, from the module on top of the folder (mod_settings_watch) at its install. With no
// part registered every call is a no-op and `closed` answers false.

#pragma once

#include <cstddef>

namespace ui::mod_settings::detail::part {

struct Hooks {
    bool (*afterRow)(size_t index, void* settings, void* body, const char** why) = nullptr;   // row `index` was just made
    bool (*endSection)(int section, void* settings, void* body, const char** why) = nullptr;  // `section` is filled
    void (*filled)() = nullptr;                    // every row's widget was set from the config (or the stage was dropped)
    void (*staged)(size_t index) = nullptr;        // a row was staged
    bool (*closed)(size_t index) = nullptr;        // a change of this row's widget stages nothing
    void (*unmade)() = nullptr;                    // the sections were dropped
};

inline Hooks g_hooks;

inline void Register(const Hooks& h) { g_hooks = h; }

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
inline bool Closed(size_t index) { return g_hooks.closed && g_hooks.closed(index); }
inline void Unmade() {
    if (g_hooks.unmade) g_hooks.unmade();
}

}  // namespace ui::mod_settings::detail::part
