// coop/dev/rig_asset_folder.cpp -- see coop/dev/rig_asset_folder.h.

#include "coop/dev/rig_asset_folder.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/game_rules.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstdint>
#include <cstdio>

namespace coop::dev::rig_asset_folder {

namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace ws = ue_wrap::world_singleton;

namespace {

// The game's two writers of mainGamemode_C.assetFolder, each copying the settings save's customAssetFolder (no other
// Blueprint names the field: mainGamemode's ubergraph at its begin play, and lib_C::setSettings, which re-applies every
// setting and runs after it, on a joiner's world among others). The folder is written after each.
// The save itself is never written: save_main.save() runs all through play and would carry the rig's path to the player's own
// data.sav.
UE_FACT_FN(kRowBeginPlay, "dev.rig_asset_folder", L"mainGamemode_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowSetSettings, "dev.rig_asset_folder", L"lib_C", L"setSettings", Declared);
constexpr int kTag = 0x52414631;          // 'RAF1'
constexpr int kTagSettings = 0x52414632;  // 'RAF2'

// The row's folder as the game writes a path: back slashes, none at the end. Empty when the row is unset.
std::string RowFolder() {
    std::string dir = coop::config::ResolveString(coop::config_registry::rows::rig_asset_folder);
    for (char& c : dir)
        if (c == '/') c = '\\';
    while (!dir.empty() && dir.back() == '\\') dir.pop_back();
    return dir;
}

// The game's Custom Content rule in force here (the process copy, ue_wrap/world/game_rules): print, a printed object's load
// and a radio's openLink refuse without it. It comes from the host's save, which every boot puts in force on the host and on
// a joiner alike, each life again: a rig host starts its New Game with new_game_rules=customContent=1. -1 when unread.
int CustomContentRule() {
    ue_wrap::game_rules::Snapshot rules;
    if (!ue_wrap::game_rules::ReadLocal(rules)) return -1;
    for (const auto& f : rules.fields)
        if (f.key == "customContent") return f.bval ? 1 : 0;
    return -1;
}

// Writes the row's folder into the gamemode's assetFolder, as the game writes a path. One line per write, naming the gamemode:
// a write happens once per gamemode, at its begin play or at arming. `when` names the route.
bool g_wrote = false;
// Tick's state: 0 = not armed, 1 = armed and the watches not settled, 2 = live, seeding the gamemode already up, 3 = done,
// -1 = refused. Check reads it.
int g_state = 0;
void WriteFolder(void* gamemode, const std::string& dir, const char* when) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(gamemode), L"assetFolder");
    if (off < 0 || !ue_wrap::field_io::WriteFStringField(gamemode, off, coop::text::FromUtf8Lossy(dir.data(), dir.size()))) {
        UE_LOGE("rig_asset_folder: the gamemode's assetFolder could not be written (%s)", when);
        return;
    }
    g_wrote = true;
    UE_LOGI("rig_asset_folder: the game's asset folder is '%s' in gamemode %p (%s)", dir.c_str(), gamemode, when);
}

// The POST of the gamemode's begin play: the game has just read its folder from the settings save (assetFolder is the save's
// value, or empty), so this write is the last one. A PRE write would be overwritten by that read.
void OnBeginPlayPost(const sg::Call& call) {
    const std::string dir = RowFolder();
    if (dir.empty() || !call.object) return;
    WriteFolder(call.object, dir, "set at the gamemode's begin play");
}

// The POST of lib_C::setSettings(__WorldContext): the library's default object runs the body, which has just copied the
// settings save's folder into the world's gamemode (getMainGamemode of the context). The gamemode is the caller when it is
// the one applying its settings, else the running world's.
void OnSetSettingsPost(const sg::Call& call) {
    const std::string dir = RowFolder();
    if (dir.empty()) return;
    // A name compare: setSettings runs a few times a world (the settings applied), never per frame. The call inside a world's
    // load is the gamemode's own (its ubergraph passes itself), so the fallback serves the later callers (the settings
    // menu, a processor, a wisp), with the world up; a null there is logged, and Check says INVALID.
    void* const gamemode =
        call.callerObject && R::ClassNameOf(call.callerObject) == L"mainGamemode_C" ? call.callerObject : ws::Gamemode();
    if (gamemode) WriteFolder(gamemode, dir, "set after lib_C::setSettings");
    else UE_LOGW("rig_asset_folder: lib_C::setSettings ran with no gamemode found -- the folder it copied stays");
}

}  // namespace

void Tick() {
    static const bool s_on = !RowFolder().empty();
    if (!s_on) return;
    if (g_state == 0 && sg::IsInstalled()) {
        sg::Acquire("rig_asset_folder");
        const bool begin = sg::WatchName(kRowBeginPlay, kTag, nullptr, &OnBeginPlayPost);
        const bool settings = sg::WatchName(kRowSetSettings, kTagSettings, nullptr, &OnSetSettingsPost);
        g_state = begin && settings ? 1 : -1;
        if (g_state < 0)
            UE_LOGE("rig_asset_folder: the gate refused a watch (begin play %d, setSettings %d)", begin ? 1 : 0, settings ? 1 : 0);
    }
    if (g_state == 1) {
        sg::ResolvePendingNames();
        if (!sg::NameWatchSettled(kRowBeginPlay, kTag) || !sg::NameWatchSettled(kRowSetSettings, kTagSettings)) return;
        if (!sg::NameWatchLive(kRowBeginPlay, kTag) || !sg::NameWatchLive(kRowSetSettings, kTagSettings)) {
            UE_LOGE("rig_asset_folder: a watch is dead (begin play %d, setSettings %d) -- the game's own asset folder stays",
                    sg::NameWatchLive(kRowBeginPlay, kTag) ? 1 : 0, sg::NameWatchLive(kRowSetSettings, kTagSettings) ? 1 : 0);
            g_state = 3;
            return;
        }
        g_state = 2;
    }
    if (g_state != 2) return;
    // The frame tail first runs after a host's game world is up, its gamemode's begin play already past: the watch covers
    // every later gamemode, and this one is written once. A gamemode born in a level load still being indexed is not yet
    // found (world_singleton), so the seed waits for the index to drain; with none loaded then, the watch has it.
    if (g_wrote) { g_state = 3; return; }
    if (void* const gamemode = ws::Gamemode()) {
        WriteFolder(gamemode, RowFolder(), "set at arming: the gamemode had begun play before the watch was live");
        g_state = 3;
    } else if (ue_wrap::object_index::Backlog() == 0) {
        g_state = 3;
    }
}

bool Check(std::string* folderOut, std::string* whyOut) {
    auto fail = [&](const std::string& why) {
        if (whyOut) *whyOut = why;
        return false;
    };
    if (g_state < 0) return fail("the script gate refused coop/dev/rig_asset_folder's watches: the folder is never written");
    if (g_state > 0 && sg::NameWatchSettled(kRowBeginPlay, kTag) && sg::NameWatchSettled(kRowSetSettings, kTagSettings) &&
        (!sg::NameWatchLive(kRowBeginPlay, kTag) || !sg::NameWatchLive(kRowSetSettings, kTagSettings)))
        return fail("a watch of coop/dev/rig_asset_folder is dead (begin play " +
                    std::to_string(sg::NameWatchLive(kRowBeginPlay, kTag) ? 1 : 0) + ", setSettings " +
                    std::to_string(sg::NameWatchLive(kRowSetSettings, kTagSettings) ? 1 : 0) + ")");
    const int rule = CustomContentRule();
    if (rule < 0) return fail("the game's Custom Content rule could not be read");
    if (rule == 0)
        return fail("the game's Custom Content rule is off: a rig host starts its New Game with new_game_rules=customContent=1, "
                    "and every join brings the host's rule to the joiner");
    const std::string dir = RowFolder();
    if (dir.empty())
        return fail("rig_asset_folder (VOTVCOOP_RIG_ASSET_FOLDER) is not set: the player's own asset folder is never used");
    void* const gamemode = ws::Gamemode();
    const int32_t off = gamemode ? R::FindPropertyOffset(R::ClassOf(gamemode), L"assetFolder") : -1;
    if (off < 0) return fail("the game's asset folder (mainGamemode_C assetFolder) could not be read");
    const std::wstring held = ue_wrap::field_io::ReadFStringAt(gamemode, off);
    if (held != coop::text::FromUtf8Lossy(dir.data(), dir.size())) {
        char where[64];
        std::snprintf(where, sizeof where, "%p", gamemode);
        return fail("the game's asset folder in gamemode " + std::string(where) + " reads '" + coop::text::ToUtf8(held) +
                    "', not the rig's '" + dir + "': coop/dev/rig_asset_folder did not write it");
    }
    if (folderOut) *folderOut = dir;
    return true;
}

}  // namespace coop::dev::rig_asset_folder
