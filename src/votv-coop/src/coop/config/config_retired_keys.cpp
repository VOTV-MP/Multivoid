// coop/config/config_retired_keys.cpp -- the keys an earlier build had, and what became of each: RetiredKeyNote, declared in
// config_registry.h. Kept apart from the row table, which holds only the keys there are.

#include "coop/config/config_registry.h"

#include <cstring>

namespace coop::config_registry {

const char* RetiredKeyNote(const char* key) {
    if (!key) return nullptr;
    struct Retired { const char* key; const char* note; };
    // Keep the newest first; a line stays here for as long as an ini written by
    // the build that had the key could still be on someone's disk.
    static const Retired kRetired[] = {
        { "net.lobby_locked",
          "retired because a game you host asks for its password whenever it has one (net.lobby_password); an empty "
          "password means anyone may join. This line does nothing now and is safe to remove." },
        { "freecam",
          "retired because the free camera has a key of its own now, in Settings, Binds (cheats.camera_key, Home by "
          "default), which works while cheats are on. This line does nothing now and is safe to remove." },
        { "ui.events_as_popups",
          "retired because each kind of message has a row of its own now, in Settings, Multiplayer: "
          "Messages (ui.messages.*), each popup, chat or not shown. This line does nothing now and is "
          "safe to remove." },
        { "ui.chat.peer_actions",
          "retired because the lines of shared work have a row of their own now, in Settings, "
          "Multiplayer: Messages (ui.messages.shared_work). This line does nothing now and is safe to "
          "remove." },
        { "ui.chat.skin_changes",
          "retired because the lines of changed skins have a row of their own now, in Settings, "
          "Multiplayer: Messages (ui.messages.skins). This line does nothing now and is safe to "
          "remove." },
        { "dev_menu_key",
          "retired together with the developer's menu it opened; the Tools window (F1 by default) has the developer "
          "switches. This line does nothing now and is safe to remove." },
        { "ragdoll_bone_overlay",
          "retired together with the ragdoll bone lines it switched on. This line does nothing now and is "
          "safe to remove." },
        { "ui.scale",
          "retired because the mod's menus are the game's own now and follow the game's scale; the chat "
          "and the nameplates have a size of their own. This line does nothing now and is safe to "
          "remove." },
        { "ui.font.menu",
          "retired because the mod's menus are the game's own now and use the game's fonts, so there is "
          "no mod font to choose for them. This line does nothing now and is safe to remove." },
        { "ui.font.chat",
          "retired when the chat became widgets of the game's own UI, which use the game's font, so there "
          "is no mod font to choose for it. This line does nothing now and is safe to remove." },
        { "ui.font.net",
          "retired when the network stats became lines of the game's own HUD, which use the HUD's font, "
          "so there is no mod font to choose for them. This line does nothing now and is safe to "
          "remove." },
        { "ui.font.toast",
          "retired because nothing drew with it -- the notices are the game's own popups, in the "
          "game's font. This line does nothing now and is safe to remove." },
        { "ui.font.nameplate",
          "retired when the nameplate became a widget of the game's own UI, which uses the game's "
          "font, so there is no mod font to choose for it. This line does nothing now and is safe "
          "to remove." },
        { "browser_native",
          "retired when the older overlay server browser was removed -- the native in-game browser is the "
          "only one now. This line does nothing and is safe to remove." },
        { "net.masters",
          "retired when the server browser went back to one official master plus a Custom "
          "one -- the first address in this list that is not the project's own was carried "
          "into net.master_custom at that launch. This line does nothing now and is safe to "
          "remove." },
        { "net.master.custom",
          "retired when the server browser got its Custom tab -- a master of your own is "
          "now the address in net.master_custom, picked with its tab in the browser. This "
          "line does nothing now and is safe to remove." },
        { "warn.perf_mods",
          "retired in b146 together with the frame-rate notice it controlled -- the mod "
          "census now only writes a line to multivoid.log and never interrupts you. This "
          "line does nothing now and is safe to remove." },
        { "player_guid",
          "retired in b144 -- your player identity moved to the file "
          "multivoid_identity.key in the mod's own folder (Mods\\Multivoid), which "
          "cannot be copied out of a screenshot. This line does nothing now and is "
          "safe to remove." },
        { "net.identity",
          "retired in b144 -- a peer's network name is now its own identity key, "
          "so there is nothing left to configure. Safe to remove." },
    };
    for (const Retired& r : kRetired)
        if (_stricmp(key, r.key) == 0) return r.note;
    return nullptr;
}

}  // namespace coop::config_registry
