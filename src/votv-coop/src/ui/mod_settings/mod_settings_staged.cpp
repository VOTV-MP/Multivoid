// ui/mod_settings/mod_settings_staged.cpp -- the store of the staged values: what each settings row's widget changed to and the
// config does not hold yet. Of the folder it calls only the chat rows' own drop, so the stage, the state pass and a
// section's own state all read it. Game thread.

#include "mod_settings_chat.h"
#include "mod_settings_detail.h"

#include <string>
#include <utility>

namespace ui::mod_settings::detail {
namespace {

struct Pending {
    bool        has = false;
    std::string token;
    std::string was;   // the value in force when the row was first staged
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

void PutStaged(size_t i, const std::string& token, std::string was) {
    if (i >= kEntryCount) return;
    if (!g_pending[i].has) g_pending[i].was = std::move(was);
    g_pending[i].has = true;
    g_pending[i].token = token;
}

const std::string& StagedOver(size_t i) {
    static const std::string none;
    return HasStaged(i) ? g_pending[i].was : none;
}

void DropStaged(size_t i) {
    if (i >= kEntryCount) return;
    g_pending[i].has = false;
    g_pending[i].token.clear();
    g_pending[i].was.clear();
}

void DropStageBut(size_t kept) {
    for (size_t i = 0; i < kEntryCount; ++i)
        if (i != kept) DropStaged(i);
    if (kept >= kEntryCount) chat_setting::DropPending();   // the only row ever kept is the one that holds it
}

void DropStage() { DropStageBut(kEntryCount); }

}  // namespace ui::mod_settings::detail
