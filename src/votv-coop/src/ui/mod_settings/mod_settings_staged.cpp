// ui/mod_settings/mod_settings_staged.cpp -- the store of the staged values: what each settings row's widget changed to and the
// config does not hold yet. It calls none of the folder, so the stage, the state pass and a section's own state all read it. Game
// thread.

#include "mod_settings_detail.h"

#include <string>

namespace ui::mod_settings::detail {
namespace {

struct Pending {
    bool        has = false;
    std::string token;
};
Pending g_pending[kEntryCount];

}  // namespace

bool HasStaged(size_t i) { return i < kEntryCount && g_pending[i].has; }

bool StagedToken(size_t i, std::string& out) {
    if (!HasStaged(i)) return false;
    out = g_pending[i].token;
    return true;
}

std::string ChosenToken(size_t i, const Entry& e) {
    std::string token;
    return StagedToken(i, token) ? token : e.read();
}

void PutStaged(size_t i, const std::string& token) {
    if (i >= kEntryCount) return;
    g_pending[i].has = true;
    g_pending[i].token = token;
}

void DropStaged(size_t i) {
    if (i >= kEntryCount) return;
    g_pending[i].has = false;
    g_pending[i].token.clear();
}

void DropStage() {
    for (size_t i = 0; i < kEntryCount; ++i) DropStaged(i);
}

}  // namespace ui::mod_settings::detail
