// coop/player/skin_registry.h -- the installed body-skin catalog behind the Settings > Multiplayer: Profile section.
//
// Three sources, one namespace: "dr_kel" (entry 0) is the native stock body and loads
// no asset; the builtin skins are the game's own kerfurOmegaV1_Skeleton bodies, addressed
// by game asset path, so no pak is needed; the pak skins are what the game's asset list holds
// under /Game/Mods/VOTVCoop, whatever pak brought them and whatever that pak is named. A skin's
// picture is not read from a file beside the pak: ui/skin_thumbs shoots it from the preview mannequin.
//
// A player's own skin file (coop/skin_file) has a name of the same namespace, IsFileSkin's form. It is not in the
// catalog, this player wears it by that name, and the name never crosses the wire. Another player wears the skin file
// their server gives out by HostSkinName's form (coop/server_skins).
//
// Entries() and PakStamp() are game thread only (the list is read through the asset registry), which
// is what makes the absence of a lock correct.
// A skin name is both a LoadObject path component and a wire field, so ONE rule validates it everywhere.

#pragma once

#include "coop/net/skin_record.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace coop::skins {

// The native (pak-less) skin: Dr. Kel, the stock player body.
inline constexpr const char* kNativeSkinName = "dr_kel";

// A shipped skin: one that every install of this game and mod has a name for. Its number crosses the wire, so it is
// written beside the name and the table is append-only: a number never moves and is never reused, since a host may
// admit another mod version. Numbers do not follow what lies on the disk: a scientist's number stands where the
// scientists' pak is missing.
struct ShippedSkin {
    uint8_t number;
    const char* name;
    const wchar_t* builtinPath;  // the game's own body mesh; nullptr for the stock body and a pak skin
};

// The table, in number order; the number of a name (0 = not shipped); the name of a number (nullptr = a number this
// build does not know). Pure table lookups, any thread.
std::span<const ShippedSkin> ShippedSkins();
uint8_t ShippedNumber(const std::string& name);
const char* ShippedName(uint8_t number);

// Whether `name` has the form of a player's own skin file, `file-` and 40 hex digits, in any case. Any thread.
bool IsFileSkin(const std::string& name);

// The name of the skin file whose id is `id` (at least 20 bytes): `file-` and its first 40 hex digits, lower case.
// Any thread.
std::string FileSkinName(std::span<const uint8_t> id);

// The name a body wears for the skin file a server gives out, `host-` and the same 40 digits: it is made from the file
// that was downloaded, never from this player's folder. Never a pick and never on the wire. Any thread.
bool IsHostSkin(const std::string& name);
std::string HostSkinName(std::span<const uint8_t> id);

// Either form: a skin that is made of a skin file, so it is not there at once and has no pak. Any thread.
bool IsBuiltSkin(const std::string& name);

// Whether another install may not have the skin a player picked, so that the backup is what others see: a pak skin or a
// skin file, a name the shipped table does not hold. Any thread.
bool OthersMayLack(const std::string& pick);

// The group a skin is listed under: the game's own bodies (the stock one among them), the scientists the mod ships, and
// the player's own (a pak's skin that is not shipped, or a skin file). Pure table lookup; any thread.
enum class Group : uint8_t { Game, Scientists, Yours };
Group GroupOf(const std::string& name);

// The name a record's backup number stands for: the shipped one, and dr_kel for a number this build does not know (a
// record from another mod version).
const char* BackupName(uint8_t number);

// The record a peer sends about its pick and its backup: a shipped pick as {its number, 0}; a pak pick as the backup's
// number with the pak skin's name (a backup that is not shipped counts as dr_kel); a skin file's as the backup's number
// and tag 3, so its name never leaves this PC, or, when `serverId` holds the 32 bytes of the id under which the server
// gives the file out, tag 2 with them. No pick = nothing said.
coop::net::SkinRecord RecordOf(const std::string& pick, const std::string& backup, const std::string& serverId = {});

// The backup a player has: the stored one when it is shipped, else the pick when that is, else dr_kel.
std::string BackupFrom(const std::string& stored, const std::string& pick);

// The boot selftest (once per process): every number that exists, pinned to its name, and the two rules above. Logs
// `skin_registry selftest: N/N PASS` or the first failing case. Returns the verdict.
bool RunSelftest();

// Pick a random skin for a NEW player identity from the four starter scientists. It runs on the boot
// thread (the config read), before the game thread's work, so it cannot ask the asset registry: it
// rolls one of the four when scientists.pak lies under LogicMods or one of its folders, else
// returns kNativeSkinName.
std::string PickRandomStarterSkin();
// Whether `name` is a skin the roll gives a new player: one of the four starters, or the stock body it falls back to. Any thread.
bool IsStarterSkin(const std::string& name);

struct SkinEntry {
    std::string name;         // the skin name: the package's own leaf, and the wire name
    std::wstring meshObject;  // a pak skin: the object name of its mesh in that package; empty otherwise
};

// [A-Za-z0-9_-], 1..48 chars. Boundary rule for ini reads, wire receives and
// the asset list alike.
bool IsValidSkinName(const std::string& name);

// A number that changes when the paks do, the key a picture of a pak skin is kept under: mixed from the name, size
// and write time of every pak under LogicMods and its folders when the list is made, one number for every pak skin,
// since which file holds a skin is not known. 0 for the stock body, the builtin skins and a name the list does not
// hold. GAME THREAD.
uint64_t PakStamp(const std::string& name);

// Builtin skins: skin name -> the full game object path of a body mesh on the
// player-compatible kerfurOmegaV1_Skeleton rig -- the rig our converter template
// kerfurOmega_KelSkin binds. nullptr when `name` is not a builtin. Pure table lookup;
// any thread.
const wchar_t* BuiltinSkinPath(const std::string& name);

// The catalog: entry 0 = dr_kel, then the builtin kerfur skins, then the pak skins, the shipped ones by number
// and the rest by name. A pak skin is the one skeletal mesh of a package directly under /Game/Mods/VOTVCoop whose
// name is a skin name other than the game's own, with a texture tex_<name> in the package tex_<name>. The first
// call that reaches the asset registry has it scan that folder and keeps the answer for the process (paks mount at
// the game's start only). Until then the stock body and the builtin skins are returned, and it is asked again on a
// call no sooner than 30 s after the last try.
// GAME THREAD ONLY; other threads use names, not the catalog.
const std::vector<SkinEntry>& Entries();

// Whether the catalog holds the asset registry's answer; false while Entries() has only the game's own skins to give.
// GAME THREAD.
bool Listed();

// The catalog's entry for `name`, compared without case as the engine compares names; null when it holds none.
// Allocates nothing once the list is read. GAME THREAD.
const SkinEntry* FindEntry(const std::string& name);

}  // namespace coop::skins
