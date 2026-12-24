// coop/config/config_player.cpp -- the readers of the player's own rows, nickname, body skin and
// backup skin, and the durability flag of the skin mint. They name game modules (the skin registry, the
// handshake's nickname cap), so they are the DLL's: the rest of the config reader core has no
// game behind it and is linked into the net library.

#include "coop/config/config.h"

#include "config_ini_read.h"
#include "config_internal.h"
#include "coop/config/config_registry.h"
#include "coop/player/skin_registry.h"  // skin names, the shipped table and PickRandomStarterSkin
#include "coop/session/player_handshake.h"  // kNickMaxChars
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <string>

namespace coop::config {

namespace {

using IniScan = internal::IniScan;

// Whether the minted identity is session-only (the mint gate, or a failed persist); the boot
// sweep reads it for its finding.
std::atomic<bool> g_identityNotDurable{false};

}  // namespace

std::wstring ReadNickname() {
    // The nickname default is the registry row's; the env name rides the row.
    const std::string nick = ResolveString(config_registry::rows::net_nick);
    // The ini holds UTF-8, widened as UTF-8: a byte-at-a-time widen turned a UTF-8 name into
    // mojibake that the sanitiser stripped whole, the root of Cyrillic nicknames not working. Lossy
    // is right here and only here (the file is ours). Composed before the cap, so a letter with a
    // loose accent counts as the one letter it is stored as. The cap is in codepoints, and that
    // many are never more than the wire's kNickMaxBytes.
    return coop::text::CapCodepoints(
        coop::text::ComposeNfc(coop::text::FromUtf8Lossy(nick.data(), nick.size())),
        coop::player_handshake::kNickMaxChars);
}

// The mint gate: the skin identity mints and persists only when the ini's answer is authoritative
// (a clean scan said absent or malformed, or the file is absent). On Unreadable (a share lock, a
// mid-stream error, bytes that are not text) it is session-only and nothing is written: reading a
// locked file as absent once minted and overwrote the real ini the moment the lock released, and a
// file saved as UTF-16 was cut to the one line the mint appended. The boot sweep reports an
// "identity not durable" finding for either outcome.
std::string ReadPlayerSkin() {
    // The persisted body-skin choice (multivoid.ini player_skin=). A new identity (an absent or
    // malformed key) rolls a random starter from the converter-skin list, filtered to the paks on
    // this install, the stock body when none; persisted at once, so the roll happens once per
    // identity.
    IniScan st = IniScan::Ok;
    IniFault fault = IniFault::None;
    std::string skin = internal::ReadLiveIniWithScan("player_skin", st, fault);
    if (!coop::skins::IsValidSkinName(skin)) {
        skin = coop::skins::PickRandomStarterSkin();
        const std::string shownSkin =
            config_registry::ValueForLog(config_registry::FindRow("player_skin"), skin);
        if (st == IniScan::Unreadable) {
            g_identityNotDurable.store(true, std::memory_order_relaxed);
            UE_LOGW("config: player_skin unreadable (multivoid.ini %s) -> '%s' "
                    "SESSION-ONLY; mint gate refuses to write over an unreadable ini",
                    IniFaultWords(fault), shownSkin.c_str());
        } else {
            // The log says whether the persist happened; on a locked file it does not.
            const bool persisted = WriteIniValue(config_registry::rows::player_skin, skin.c_str());
            if (!persisted) g_identityNotDurable.store(true, std::memory_order_relaxed);
            // A rolled shipped skin is the backup too.
            if (coop::skins::ShippedNumber(skin) != 0)
                SetValue(config_registry::rows::player_backup_skin, skin.c_str());
            UE_LOGI("config: player_skin absent/invalid -> random starter '%s' (%s)",
                    shownSkin.c_str(),
                    persisted ? "persisted to multivoid.ini" : "SESSION-ONLY -- ini write failed");
        }
    }
    return skin;
}

// A stored value that is not a shipped skin counts as absent: the backup is then the pick, persisted, when the pick is
// shipped, else the stock body, not persisted (coop::skins::BackupFrom).
std::string ReadBackupSkin(const std::string& pick) {
    IniScan st = IniScan::Ok;
    IniFault fault = IniFault::None;
    const std::string stored =
        internal::ReadLiveIniWithScan(config_registry::rows::player_backup_skin.row->key, st, fault);
    const std::string backup = coop::skins::BackupFrom(stored, pick);
    // An old settings file has none: a shipped pick becomes it. Nothing is written over an unreadable ini.
    if (coop::skins::ShippedNumber(stored) == 0 && coop::skins::ShippedNumber(pick) != 0 && st != IniScan::Unreadable)
        SetValue(config_registry::rows::player_backup_skin, backup.c_str());
    return backup;
}

bool IdentityNotDurable() { return g_identityNotDurable.load(std::memory_order_relaxed); }

}  // namespace coop::config
