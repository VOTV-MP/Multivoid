// coop/creatures/creature_show_table.h -- what a creature class can show, as two lists both machines of a game build
// alike from the class itself, so that a show can be named by an index into one of them.
//   - ASSETS: every SoundBase, ParticleSystem, AnimMontage, SoundAttenuation, SkeletalMesh and BlendSpaceBase that
//     the functions of the class and of the classes above it reference (UStruct::ScriptAndPropertyObjectReferences, the
//     engine's own list of what a body's bytecode names), with every one the class's default object holds in an object
//     property or an array of them; sorted by object path, each once. A reference keeps its asset in memory, so nothing
//     is loaded to play or wear one.
//   - COMPONENTS: the ObjectProperty members typed with an ActorComponent, in class order, the root class's first.
//   - TAG: 16 bits of a hash of the asset paths, so that two machines can tell their lists are alike.
// Coop layer; game thread.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace coop::creature_show_table {

enum class AssetKind : uint8_t { None, Sound, Effect, Montage, Attenuation, SkeletalMesh, BlendSpace };

// What `asset` is, by its class and the classes above it; None for everything a show or a look does not carry.
AssetKind KindOf(void* asset);

struct Asset {
    void* object;
    std::wstring path;
    AssetKind kind;
};
struct Component {
    std::wstring name;
    int32_t offset;       // where the actor holds it
    void* propertyClass;  // the class the member is typed with
};
struct Lists {
    std::vector<Asset> assets;
    std::vector<Component> components;
    int functions = 0;  // functions read over the class chain
    int unread = 0;     // of those, the ones whose reference array did not read as an array
    uint16_t tag = 0;   // of the asset paths
};

// The lists of `cls`, built at the first ask and kept while the class object lives; null for a null class, and while
// the object index lists no default object of it (said once; asked again next time).
const Lists* Of(void* cls);

// The lists of `cls` when they were built, else null; builds nothing, so a hook may ask.
const Lists* Peek(void* cls);

// The index of `asset` among the lists' assets, -1 when it is not listed.
int AssetIndex(const Lists& lists, void* asset);

// The index of the component member of `actor`, an instance of the lists' class, that holds `component`; -1 when none.
int ComponentIndex(const Lists& lists, void* actor, void* component);

}  // namespace coop::creature_show_table
