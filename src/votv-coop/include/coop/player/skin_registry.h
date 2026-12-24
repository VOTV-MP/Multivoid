// coop/player/skin_registry.h -- the installed body-skin catalog behind the Settings > Multiplayer: Profile section.
//
// Three sources, one namespace: "dr_kel" (entry 0) is the native stock body and loads
// no asset; the builtin skins are the game's own kerfurOmegaV1_Skeleton bodies, addressed
// by game asset path, so no pak is needed; converter paks under LogicMods carry the rest,
// a single-skin pak's stem being both the skin name and the package name the runtime
// loads. A BUNDLE pak carries several skins, and since assets are addressed by their
// internal paths its filename says nothing: the shipped table names a bundle's members. A skin's
// picture is not read from a file beside the pak: ui/skin_thumbs shoots it from the preview mannequin.
//
// The catalog half is filesystem only and Entries() has game-thread callers only (the Profile
// section and the dev skin_thumb_probe), which is what makes the absence of a lock correct. The
// usability half loads assets, so it is game-thread-only with storage of its own.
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
    const char* bundle;          // the stem of the bundle pak that carries it; nullptr for every other
};

// The table, in number order; the number of a name (0 = not shipped); the name of a number (nullptr = a number this
// build does not know). Pure table lookups, any thread.
std::span<const ShippedSkin> ShippedSkins();
uint8_t ShippedNumber(const std::string& name);
const char* ShippedName(uint8_t number);

// Whether another install may not have the skin a player picked, so that the backup is what others see: a pak skin, a
// name the shipped table does not hold. Any thread.
bool OthersMayLack(const std::string& pick);

// The name a record's backup number stands for: the shipped one, and dr_kel for a number this build does not know (a
// record from another mod version).
const char* BackupName(uint8_t number);

// The record a peer sends about its pick and its backup: a shipped pick as {its number, 0}; a pak pick as the backup's
// number with the pak's name (a backup that is not shipped counts as dr_kel). No pick = nothing said.
coop::net::SkinRecord RecordOf(const std::string& pick, const std::string& backup);

// The backup a player has: the stored one when it is shipped, else the pick when that is, else dr_kel.
std::string BackupFrom(const std::string& stored, const std::string& pick);

// The boot selftest (once per process): every number that exists, pinned to its name, and the two rules above. Logs
// `skin_registry selftest: N/N PASS` or the first failing case. Returns the verdict.
bool RunSelftest();

// Pick a random skin for a NEW player identity from the curated starter list, filtered to
// what the installed paks actually PROVIDE. "Provides" is the load-bearing word: it asks
// whether some pak under LogicMods carries the skin -- its own <name>.pak, or a bundle that
// lists it -- never whether <name>.pak exists on disk. Asking the filesystem fails silently
// against a shared pak: no candidate file exists, the list comes back empty, and every new
// identity falls back to the stock body while looking like a content decision. Returns
// kNativeSkinName when none of the list is available, never a pak name: on an install
// carrying no starter pak, a pak named "default" is one more name that cannot load. Boot
// thread (the config read); touches the filesystem once.
std::string PickRandomStarterSkin();

struct SkinEntry {
    std::string name;   // the SKIN name = package name = wire name (a single-skin
                        // pak's stem, or a bundle member -- never a bundle's stem)
    uint64_t stamp = 0; // PakStamp's value, read once when the catalog was scanned
};

// Does a skin's mesh actually EXIST on this machine? A pak is not a skin: the scan offers
// the stem of every .pak under LogicMods, so ANOTHER MOD's pak -- DebugMod, FusionPatch_P --
// is listed and resolves to no skin anywhere. Picking one used to persist and announce it,
// which diverged every peer to the native body while the local one silently kept the skin it
// already wore.
//
// THE VERDICT IS NOT A FIELD ON `SkinEntry`, and that is the whole design: a rescan
// `clear()`s and reallocates the catalog, so a verdict kept in it would be written through a
// vector that moves. NAMES go to the judge BY VALUE, once per scan, and VERDICTS come back
// through a small store of their own.
enum class Usable : uint8_t { Unknown, Yes, No };

// GAME THREAD. After a scan: hand the judge (ResolvePending) the names to ask about. Copies.
void RequestUsabilityScan(std::vector<std::string> names);

// GAME THREAD. Answer at most `budget` outstanding names. Cheap and self-limiting: each name
// is asked once per scan and the engine caches the load. Its one caller is the Profile section's
// tick, while the section is on screen (the dev skin probe asks for its own scan).
void ResolvePending(int budget);

// GAME THREAD. `Unknown` means NOT YET ASKED -- never "bad"; a caller that hides Unknown
// would blank the picker for the first frames after a scan.
Usable UsabilityOf(const std::string& name);

// [A-Za-z0-9_-], 1..48 chars. Boundary rule for ini reads, wire receives and
// pak-dir scans alike.
bool IsValidSkinName(const std::string& name);

// A number that changes when the pak providing a skin does (its last-write time and size, mixed): the key a picture of the skin
// is kept under. 0 for the stock body and the builtin skins, which have no pak, for a name no pak provides, and for a pak that
// cannot be read. Read from the catalog (the stamp taken when it was scanned, so a rescan is what notices a changed pak); touches
// no filesystem unless the catalog was never scanned. GAME THREAD.
uint64_t PakStamp(const std::string& name);

// Builtin skins: skin name -> the full game object path of a body mesh on the
// player-compatible kerfurOmegaV1_Skeleton rig -- the rig our converter template
// kerfurOmega_KelSkin binds. nullptr when `name` is not a builtin. Pure table lookup;
// any thread.
const wchar_t* BuiltinSkinPath(const std::string& name);

// The catalog: entry 0 = dr_kel, then the builtin kerfur skins, then the skins the
// installed paks provide -- one entry per single-skin pak's stem, or one entry per
// MEMBER for a bundle pak (invalid stems skipped + logged; a pak shadowing a builtin
// name is skipped -- builtins win). Scans every LogicMods subfolder. First call scans;
// rescan=true re-scans (the Profile section's showing). GAME THREAD ONLY;
// other threads use names, not the catalog.
const std::vector<SkinEntry>& Entries(bool rescan = false);

}  // namespace coop::skins
