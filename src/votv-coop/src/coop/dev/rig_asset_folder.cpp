// coop/dev/rig_asset_folder.cpp -- see coop/dev/rig_asset_folder.h.

#include "coop/dev/rig_asset_folder.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>

namespace coop::dev::rig_asset_folder {

namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

namespace {

UE_FACT_FN(kRowBeginPlay, "dev.rig_asset_folder", L"mainGamemode_C", L"ReceiveBeginPlay", Declared);
constexpr int kTag = 0x52414631;  // 'RAF1'

// The row's folder as the game writes a path: back slashes, none at the end. Empty when the row is unset.
std::string RowFolder() {
    std::string dir = coop::config::ResolveString(coop::config_registry::rows::rig_asset_folder);
    for (char& c : dir)
        if (c == '/') c = '\\';
    while (!dir.empty() && dir.back() == '\\') dir.pop_back();
    return dir;
}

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

// The POST of the gamemode's begin play: the game has just read its folder from the settings save (assetFolder is the save's
// value, or empty), so this write is the last one. A PRE write would be overwritten by that read.
void OnBeginPlayPost(const sg::Call& call) {
    const std::string dir = RowFolder();
    if (dir.empty() || !call.object) return;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(call.object), L"assetFolder");
    if (off < 0 || !ue_wrap::field_io::WriteFStringField(call.object, off, std::wstring(dir.begin(), dir.end()))) {
        UE_LOGE("rig_asset_folder: the gamemode's assetFolder could not be written at its begin play");
        return;
    }
    static bool s_said = false;
    if (s_said) return;
    s_said = true;
    UE_LOGI("rig_asset_folder: the game's asset folder is '%s' (set at the gamemode's begin play)", dir.c_str());
}

}  // namespace

void Tick() {
    static const bool s_on = !RowFolder().empty();
    if (!s_on) return;
    // 0 = not armed, 1 = armed and the watch not settled, 2 = settled, -1 = refused.
    static int s_state = 0;
    if (s_state == 0 && sg::IsInstalled()) {
        sg::Acquire("rig_asset_folder");
        s_state = sg::WatchName(kRowBeginPlay, kTag, nullptr, &OnBeginPlayPost) ? 1 : -1;
        if (s_state < 0) UE_LOGE("rig_asset_folder: the gate refused the watch on mainGamemode_C::ReceiveBeginPlay");
    }
    if (s_state != 1) return;
    sg::ResolvePendingNames();
    if (!sg::NameWatchSettled(kRowBeginPlay, kTag)) return;
    s_state = 2;
    if (!sg::NameWatchLive(kRowBeginPlay, kTag))
        UE_LOGE("rig_asset_folder: the begin-play watch is dead -- the game's own asset folder stays");
}

bool Check(std::string* folderOut, std::string* whyOut) {
    auto fail = [&](const std::string& why) {
        if (whyOut) *whyOut = why;
        return false;
    };
    if (!AllowCustomContent()) return fail("the Custom Content rule could not be set on");
    const std::string dir = RowFolder();
    if (dir.empty())
        return fail("rig_asset_folder (VOTVCOOP_RIG_ASSET_FOLDER) is not set: the player's own asset folder is never used");
    void* const gamemode = R::FindObjectByClass(L"mainGamemode_C");
    const int32_t off = gamemode ? R::FindPropertyOffset(R::ClassOf(gamemode), L"assetFolder") : -1;
    if (off < 0) return fail("the game's asset folder (mainGamemode_C assetFolder) could not be read");
    const std::wstring held = ue_wrap::field_io::ReadFStringAt(gamemode, off);
    if (held != std::wstring(dir.begin(), dir.end()))
        return fail("the game's asset folder reads '" + coop::text::ToUtf8(held) + "', not the rig's '" + dir +
                    "': the begin-play watch of coop/dev/rig_asset_folder did not write it");
    if (folderOut) *folderOut = dir;
    return true;
}

}  // namespace coop::dev::rig_asset_folder
