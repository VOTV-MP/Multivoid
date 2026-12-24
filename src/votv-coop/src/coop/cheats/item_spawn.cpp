// coop/cheats/item_spawn.cpp -- see coop/cheats/item_spawn.h.

#include "coop/cheats/item_spawn.h"

#include "coop/cheats/item_catalog.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/votv_lib.h"
#include "ue_wrap/world/world_singleton.h"

#include <cmath>
#include <string>
#include <unordered_set>

namespace coop::cheats::item_spawn {
namespace {

namespace E = ue_wrap::engine;

constexpr float kFrontCm = 200.f;    // ahead of the player, for "in front"
constexpr float kBesideCm = 80.f;    // ahead of the player, for "at the player": clear of the body
constexpr float kLiftCm = 40.f;      // above the player's pivot, so a prop falls onto the floor and not into it
constexpr float kStackCm = 35.f;     // each further prop of one request, higher

// Where the player in `slot` stands and which way they face (a unit vector in the ground plane). False when the body
// has no place to read.
bool BodyOf(int slot, ue_wrap::FVector& at, float& fx, float& fy) {
    auto& reg = coop::players::Registry::Get();
    if (slot == 0) {
        void* const local = reg.Local();
        if (!local || !E::TryGetActorLocation(local, at)) return false;
        float yawDeg = 0.f;
        if (void* const ctrl = ue_wrap::world_identity::LocalController()) yawDeg = E::GetControlRotation(ctrl).Yaw;
        const float rad = yawDeg * 0.0174532925f;
        fx = std::cos(rad);
        fy = std::sin(rad);
        return true;
    }
    if (slot < 0 || slot >= coop::players::kMaxPeers) return false;
    coop::RemotePlayer* const puppet = reg.Puppet(static_cast<uint8_t>(slot));
    if (!puppet || !puppet->valid() || !puppet->HasPose() || !puppet->TryGetLocation(at)) return false;
    const ue_wrap::FVector aim = puppet->GetSyncedAimDirection();
    const float len = std::sqrt(aim.X * aim.X + aim.Y * aim.Y);
    if (!(len > 0.001f)) return false;
    fx = aim.X / len;
    fy = aim.Y / len;
    return true;
}

// The class an item of its own is spawned as, or null when it has none. A name that has no class is remembered, so its
// failing load (a probe of the package, an engine warning) runs once. Game thread.
void* LoadItemClass(const std::wstring& canonical) {
    static std::unordered_set<std::wstring> sNoClass;
    if (sNoClass.find(canonical) != sNoClass.end()) return nullptr;
    const std::wstring path = L"/Game/objects/prop_" + canonical + L".prop_" + canonical + L"_C";
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(path.c_str());
    if (!cls) sNoClass.insert(canonical);
    return cls;
}

// The game's own spelling of `name`; Ok when its list holds it.
Result Listed(std::string_view name, std::wstring& canonical) {
    switch (coop::cheats::item_catalog::Resolve(name, canonical)) {
        case coop::cheats::item_catalog::Lookup::Found: return Result::Ok;
        case coop::cheats::item_catalog::Lookup::Unfilled: return Result::NotReady;
        case coop::cheats::item_catalog::Lookup::Unknown: break;
    }
    return Result::UnknownItem;
}

// The gamemode's own spawn verb, which reads the row, in this world.
struct ListSpawn {
    void* gamemode = nullptr;
    void* fn = nullptr;
};
ListSpawn FindListSpawn() {
    ListSpawn v;
    v.gamemode = ue_wrap::world_singleton::Gamemode();
    if (v.gamemode)
        v.fn = ue_wrap::reflection::FindFunction(ue_wrap::reflection::ClassOf(v.gamemode), L"spawnPropThroughGamemode");
    return v;
}

// One of the row at `xform` by that verb; the actor it made, or null.
void* CallListSpawn(const ListSpawn& v, const std::wstring& canonical, const ue_wrap::FTransform& xform) {
    ue_wrap::ParamFrame f(v.fn);
    const ue_wrap::reflection::FName row = ue_wrap::fname_utils::StringToFName(canonical);
    if (f.valid() && f.SetRaw(L"prop", &row, sizeof(row)) && f.SetRaw(L"InputPin", &xform, sizeof(xform)) &&
        f.Set<int32_t>(L"Amount", 1) && ue_wrap::Call(v.gamemode, f))
        return f.Get<void*>(L"actor ");
    return nullptr;
}

}  // namespace

bool SpawnClassName(std::string_view name, std::wstring& className, void** out, bool atPoint) {
    UE_ASSERT_GAME_THREAD("item_spawn::SpawnClassName");
    className.clear();
    std::wstring canonical;
    if (coop::cheats::item_catalog::Resolve(name, canonical) != coop::cheats::item_catalog::Lookup::Found) return false;
    void* cls = atPoint ? nullptr : LoadItemClass(canonical);
    if (!cls) {   // the game's own verb reads the row, and the row names the class
        void* const gamemode = ue_wrap::world_singleton::Gamemode();
        ue_wrap::votv_lib::PropObject obj;
        if (!gamemode || !ue_wrap::votv_lib::PropToObject(ue_wrap::fname_utils::StringToFName(canonical), gamemode, obj))
            return false;
        cls = obj.objectClass;
    }
    if (!cls) return false;
    if (out) *out = cls;
    className = ue_wrap::reflection::ToString(ue_wrap::reflection::NameOf(cls));
    return !className.empty();
}

Result Spawn(std::string_view name, int count, int slot, bool inFront, std::vector<void*>& made, std::wstring* listed) {
    UE_ASSERT_GAME_THREAD("item_spawn::Spawn");
    std::wstring canonical;
    if (const Result r = Listed(name, canonical); r != Result::Ok) return r;
    if (listed) *listed = canonical;
    const std::wstring path = L"/Game/objects/prop_" + canonical + L".prop_" + canonical + L"_C";
    // Beside a player, an item with a class of its own is spawned as that class. The rest of the game's list (food, a row
    // of the generic prop, a row that names another class) is spawned by the gamemode's own verb, which reads the row.
    void* const cls = LoadItemClass(canonical);
    const ListSpawn verb = cls ? ListSpawn{} : FindListSpawn();
    if (!cls && !verb.fn) {
        UE_LOGI("cheats: no class at %ls and no list spawn in this world", path.c_str());
        return Result::UnknownItem;
    }
    ue_wrap::FVector at{};
    float fx = 1.f, fy = 0.f;
    if (!BodyOf(slot, at, fx, fy)) return Result::NoPlace;
    const float ahead = inFront ? kFrontCm : kBesideCm;
    for (int i = 0; i < count; ++i) {
        const ue_wrap::FVector where{at.X + fx * ahead, at.Y + fy * ahead, at.Z + kLiftCm + kStackCm * static_cast<float>(i)};
        if (void* const actor = cls ? E::SpawnActor(cls, where) : CallListSpawn(verb, canonical, ue_wrap::MakeTransform(where)))
            made.push_back(actor);
    }
    UE_LOGI("cheats: spawned %zu of %d x '%ls' %s slot %d at (%.0f, %.0f, %.0f)", made.size(), count, canonical.c_str(),
            inFront ? "in front of" : "at", slot, at.X, at.Y, at.Z);
    return made.empty() ? Result::Failed : Result::Ok;
}

Result SpawnAt(std::string_view name, const ue_wrap::FVector& at, float yawDeg, std::vector<void*>& made,
               std::wstring* listed) {
    UE_ASSERT_GAME_THREAD("item_spawn::SpawnAt");
    std::wstring canonical;
    if (const Result r = Listed(name, canonical); r != Result::Ok) return r;
    if (listed) *listed = canonical;
    const ListSpawn verb = FindListSpawn();
    if (!verb.fn) {
        UE_LOGI("cheats: no list spawn in this world for '%ls'", canonical.c_str());
        return Result::UnknownItem;
    }
    ue_wrap::FTransform xform = ue_wrap::MakeTransform(at);
    E::RotatorToQuat(0.f, yawDeg, 0.f, xform.RotX, xform.RotY, xform.RotZ, xform.RotW);
    if (void* const actor = CallListSpawn(verb, canonical, xform)) made.push_back(actor);
    UE_LOGI("cheats: spawned %zu of 1 x '%ls' at the point (%.0f, %.0f, %.0f)", made.size(), canonical.c_str(), at.X, at.Y,
            at.Z);
    return made.empty() ? Result::Failed : Result::Ok;
}

}  // namespace coop::cheats::item_spawn
