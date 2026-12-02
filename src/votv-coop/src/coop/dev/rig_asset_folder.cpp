// coop/dev/rig_asset_folder.cpp -- see coop/dev/rig_asset_folder.h.

#include "coop/dev/rig_asset_folder.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"

#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <cstdint>

namespace coop::dev::rig_asset_folder {

namespace R = ue_wrap::reflection;

namespace {

// The game's Custom Content rule, in this process's rules and never saved: print and a printed object's load, and a radio's
// openLink, refuse without it. Every peer's, as a save that allows it gives every peer.
bool AllowCustomContent() {
    void* const instance = R::FindObjectByClass(L"mainGameInstance_C");
    void* const cls = instance ? R::ClassOf(instance) : nullptr;
    const int32_t rules = cls ? R::FindPropertyOffset(cls, L"gameRules") : -1;
    void* const type = cls ? R::PropertyInnerStruct(cls, L"gameRules") : nullptr;
    const int32_t rule = type ? R::FindPropertyOffsetByPrefix(type, L"customContent_") : -1;
    if (rules < 0 || rule < 0) return false;
    static_cast<uint8_t*>(instance)[rules + rule] = 1;
    return true;
}

}  // namespace

const char* Point(std::string* folderOut) {
    if (!AllowCustomContent()) return "the Custom Content rule could not be set on";
    std::string dir = coop::config::ResolveString(coop::config_registry::rows::rig_asset_folder);
    for (char& c : dir)
        if (c == '/') c = '\\';
    while (!dir.empty() && dir.back() == '\\') dir.pop_back();
    if (dir.empty())
        return "rig_asset_folder (VOTVCOOP_RIG_ASSET_FOLDER) is not set: the player's own asset folder is never used";
    void* const gamemode = R::FindObjectByClass(L"mainGamemode_C");
    const int32_t off = gamemode ? R::FindPropertyOffset(R::ClassOf(gamemode), L"assetFolder") : -1;
    if (off < 0 || !ue_wrap::field_io::WriteFStringField(gamemode, off, std::wstring(dir.begin(), dir.end())))
        return "the game's asset folder (mainGamemode_C assetFolder) could not be set";
    if (folderOut) *folderOut = dir;
    return nullptr;
}

}  // namespace coop::dev::rig_asset_folder
