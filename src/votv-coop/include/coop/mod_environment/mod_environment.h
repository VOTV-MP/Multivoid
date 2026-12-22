// coop/mod_environment/mod_environment.h -- the other mods sharing this process, by name and version.
//
// Read from files alone (no engine, no reflection), so it runs before any world exists. A UE4SS mod counts by UE4SS's own rule
// (reference/RE-UE4SS/UE4SS/src/UE4SSProgram.cpp, setup_mods and start_mods): its folder holds Scripts or dlls, and mods.txt
// names it with a 1 or it holds enabled.txt, which starts it even over a 0. A foreign pak under Content\Paks\LogicMods counts
// too, and a pak folder named like a counted mod's folder is that one mod. Multivoid and the mods UE4SS ships are not counted.

#pragma once

#include <string>
#include <vector>

namespace coop::mod_environment {

// UTF-8, filtered as a displayed name (control and invisible characters dropped) and cut to 64 characters; `version` is empty
// when the mod has no manifest.
struct OtherMod {
    std::string name;
    std::string version;
};

// A mod as a player reads it: the name, and the version after it when there is one.
std::string NameAndVersion(const OtherMod& mod);

// The folders a census reads.
struct Roots {
    std::wstring mods;       // UE4SS's mods folder
    std::wstring logicPaks;  // Content\Paks\LogicMods
    std::wstring ownFolder;  // the name of the folder Multivoid's data lies in; empty when unknown
};

// This install's folders: the mods folder is the one Multivoid's own package stands in, else Mods beside the executable.
Roots InstallRoots();

// The census of those folders, sorted by name. Reads files and nothing else; `readEnabledTxt` off leaves the enabled.txt half
// out, which only the drill's red does.
std::vector<OtherMod> Census(const Roots& roots, bool readEnabledTxt = true);

// Takes the census of this install once and logs it. One directory read at boot.
void Run();

// What Run found; empty before it. Any thread.
const std::vector<OtherMod>& Others();

}  // namespace coop::mod_environment
