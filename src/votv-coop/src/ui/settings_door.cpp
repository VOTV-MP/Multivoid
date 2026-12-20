// ui/settings_door.cpp -- see ui/settings_door.h.

#include "ui/settings_door.h"

#include "coop/config/config_registry.h"
#include "ue_wrap/core/log.h"

namespace ui::settings_door {
namespace {

OpenFn g_open = nullptr;

}  // namespace

void Install(OpenFn open) { g_open = open; }

bool OpenAt(const coop::config_registry::Row& row, BackFn back) {
    if (!g_open) {
        UE_LOGW("settings_door: no opener is installed: Settings is not opened for '%s'", row.key);
        return false;
    }
    return g_open(row, back);
}

}  // namespace ui::settings_door
