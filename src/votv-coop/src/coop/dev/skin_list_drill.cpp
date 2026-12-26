// coop/dev/skin_list_drill.cpp -- see coop/dev/skin_list_drill.h.

#include "coop/dev/skin_list_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/client_model.h"
#include "coop/player/skin_registry.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"

#include <cstddef>
#include <string>

namespace coop::dev::skin_list_drill {
namespace {

namespace RV = coop::rig_verdict;

constexpr const char* kTag = "skin-list";

// The catalog printed, then the row's names judged in their order: the first that does not hold ends the drill. A run
// that loaded no pak skin has measured nothing of the paks.
void Judge(const std::string& spec) {
    for (const coop::skins::SkinEntry& e : coop::skins::Entries())
        UE_LOGI("[SKIN-LIST] %s object=%ls stamp=%llx", e.name.c_str(), e.meshObject.c_str(),
                static_cast<unsigned long long>(coop::skins::PakStamp(e.name)));
    if (!coop::skins::Listed()) {
        RV::Say(kTag, RV::Outcome::Invalid, "the game's asset list was not read");
        return;
    }
    const size_t listed = coop::skins::Entries().size();
    size_t loaded = 0;  // of the wanted names, the pak skins whose mesh and texture loaded
    for (size_t at = 0; at <= spec.size();) {
        size_t end = spec.find(',', at);
        if (end == std::string::npos) end = spec.size();
        std::string name = spec.substr(at, end - at);
        at = end + 1;
        const size_t first = name.find_first_not_of(" \t");
        if (first == std::string::npos) continue;
        name = name.substr(first, name.find_last_not_of(" \t") - first + 1);
        const bool absent = name[0] == '!';
        if (absent) name.erase(0, 1);
        const coop::skins::SkinEntry* const entry = coop::skins::FindEntry(name);
        if (absent) {
            if (!entry) continue;
            RV::Say(kTag, RV::Outcome::Fail, "'%s' is listed and must not be", name.c_str());
            return;
        }
        if (!entry) {
            RV::Say(kTag, RV::Outcome::Fail, "'%s' is not listed", name.c_str());
            return;
        }
        if (!coop::client_model::CanWearSkin(entry->name)) {
            RV::Say(kTag, RV::Outcome::Fail, "'%s' is listed and its mesh or texture does not load", name.c_str());
            return;
        }
        if (!entry->meshObject.empty()) ++loaded;
    }
    if (loaded == 0) {
        RV::Say(kTag, RV::Outcome::Invalid, "no pak skin was wanted and loaded");
        return;
    }
    RV::Say(kTag, RV::Outcome::Pass, "%zu listed, %zu loaded", listed, loaded);
}

}  // namespace

void Tick() {
    static const std::string spec = coop::config::ResolveString(::coop::config_registry::rows::skin_list_drill);
    static bool done = false;
    if (spec.empty() || done) return;
    // The main menu proper: the game's menu widget, not the pause menu.
    void* const menu = ue_wrap::ui_menu::GamemodeMenu();
    if (!menu || ue_wrap::ui_menu::IsPauseInstance(menu)) return;
    done = true;
    Judge(spec);
    ue_wrap::log::Flush();
}

}  // namespace coop::dev::skin_list_drill
