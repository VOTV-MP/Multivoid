// ue_wrap/world/map_assets.h -- whether the game ships a map of a name, and where.
//
// A save names the level it opens on, and a name the game does not ship must be refused with its reason, not opened: an
// `open` of a missing map fails inside the engine's travel and the boot would wait out its cap. The answer comes from the
// engine's own asset registry (the game's index of every cooked asset, reached by reflection as ue_wrap/core/class_resolve
// reaches it: AssetRegistryHelpers::GetAssetRegistry, then GetAssetsByPath over /Game), keeping the assets of the class
// World. The registry is the cooked list for the whole process, so it is walked once and the map names kept. Engine read
// only: no gameplay or co-op state. Game thread.

#pragma once

#include <string>

namespace ue_wrap::map_assets {

enum class Lookup {
    Found,         // the registry holds a World asset of that name; `packagePath` is its package
    Absent,        // it was read and holds none
    Unreachable,   // the registry could not be reached or read, so nothing is known
};

// Looks `name` up without regard to case, as the engine's names compare. `packagePath` is "/Game/.../<name>" on Found
// and left empty otherwise. An Unreachable answer is not kept: the next call asks the registry again.
Lookup Find(const std::wstring& name, std::wstring& packagePath);

}  // namespace ue_wrap::map_assets
