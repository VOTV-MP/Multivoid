// coop/dev/dish_server_drill_stage.cpp -- the repair arms' acts and readings on this machine: see
// dish_server_drill_repair.h. No turns and no verdict here.

#include "dish_server_drill_repair.h"

#include "coffee_drill_detail.h"       // SpawnProp: a prop with its name written before it begins (src-local)
#include "dish_server_drill_detail.h"  // the farm's rows (src-local)
#include "drill_turns.h"               // OnGT and Poll (src-local)

#include "coop/interactables/floppy_slot_sync.h"
#include "coop/interactables/server_upgrade_sync.h"
#include "coop/interactables/serverbox_sync.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_key_index.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/floppy_slot.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace coop::dev::dish_server_drill::repair {
namespace {

namespace D  = detail;
namespace E  = ue_wrap::engine;
namespace FS = ue_wrap::floppy_slot;
namespace OI = ue_wrap::object_index;
namespace PR = ue_wrap::prop;
namespace R  = ue_wrap::reflection;
namespace SB = ue_wrap::serverbox;
namespace TU = coop::dev::drill_turns;

constexpr const wchar_t* kDiscClass = L"prop_floppyDisc_R_C";
constexpr const wchar_t* kWallPath = L"/Game/objects/customWall_unfinished.customWall_unfinished_C";
constexpr const wchar_t* kNoRow = L"dishrepair_error";  // a name no row of list_props has
constexpr float kAheadCm = 350.f;
constexpr float kLiftCm = 150.f;
constexpr float kWallNearCm = 200.f;

void* BoxOf(const std::string& key) {
    D::Farm farm;
    return D::ReadFarm(farm) ? D::BoxByKey(farm, key) : nullptr;
}

void* LiveProp(const std::string& key) {
    return key.empty() ? nullptr : coop::prop_key_index::Find(std::wstring(key.begin(), key.end()));
}

std::string KeyOfProp(void* prop) {
    const std::wstring key = prop ? PR::GetKeyString(prop) : std::wstring();
    return key == L"None" ? std::string() : D::Narrow(key);
}

bool WriteInt(void* obj, const wchar_t* name, int32_t value) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    if (off < 0) return false;
    std::memcpy(static_cast<uint8_t*>(obj) + off, &value, sizeof(value));
    return true;
}

Values ValuesOf(void* box) {
    Values v;
    if (!box) return v;
    v.found = true;
    v.broken = SB::ReadIsBroken(box);
    SB::RepairState repair{};
    if (SB::ReadRepairState(box, repair)) {
        v.damaged = repair.damaged;
        v.minigame = repair.minigame;
    }
    int32_t upg = -1;
    if (SB::ReadUpgrades(box, upg)) v.upg = upg;
    FS::Scalars st{};
    FS::Content c{};
    if (FS::ReadScalars(FS::DeviceKind::ServerBox, box, st)) {
        v.disc = st.floppyType;
        if (st.floppyType >= 0 && FS::ReadContent(FS::DeviceKind::ServerBox, box, c))
            v.discKey = D::Narrow(FS::ObjectDataKey(c.objectData));
    }
    return v;
}

}  // namespace

Values ReadValues(const std::string& key) { return ValuesOf(BoxOf(key)); }

std::string Say(const Values& v) {
    if (!v.found) return "no-box";
    return TU::Text("broken=%d damaged=%d upg=%d disc=%s", v.broken ? 1 : 0, v.damaged ? 1 : 0, v.upg,
                    v.disc < 0 ? "empty" : v.discKey.c_str());
}

std::vector<Ident> DishBoxes() {
    std::vector<Ident> out;
    D::Farm farm;
    if (!D::ReadFarm(farm)) return out;
    for (const D::BoxRow& b : farm.boxes)
        if (b.live && b.dish >= 0) out.push_back({D::Narrow(b.key), b.box, R::InternalIndexOf(b.box)});
    return out;
}

int Changed(const std::vector<Ident>& was) {
    D::Farm farm;
    if (!D::ReadFarm(farm)) return static_cast<int>(was.size());
    int changed = 0;
    for (const Ident& w : was) {
        void* const now = D::BoxByKey(farm, w.key);
        if (now != w.box || R::InternalIndexOf(now) != w.index) ++changed;
    }
    return changed;
}

std::vector<std::string> CleanBoxes(bool dishes, const std::set<std::string>& exclude) {
    std::vector<std::pair<int, std::string>> found;
    D::Farm farm;
    if (!D::ReadFarm(farm)) return {};
    for (const D::BoxRow& b : farm.boxes) {
        if (!b.live || (b.dish >= 0) != dishes) continue;
        const std::string key = D::Narrow(b.key);
        if (key.empty() || key == "None" || exclude.count(key)) continue;
        const Values v = ValuesOf(b.box);
        if (v.found && !v.broken && !v.damaged && v.upg == 0 && v.disc < 0) found.emplace_back(b.dish, key);
    }
    std::sort(found.begin(), found.end());
    std::vector<std::string> keys;
    for (const auto& f : found) keys.push_back(f.second);
    return keys;
}

bool Break(const std::string& key) {
    void* const box = BoxOf(key);
    return box && SB::CallBreakServer(box) && SB::ReadIsBroken(box);
}

bool Damage(const std::string& key) {
    void* const box = BoxOf(key);
    SB::RepairState repair{};
    if (!box || !SB::ReadRepairState(box, repair)) return false;
    repair.damaged = true;
    return SB::WriteRepairState(box, repair);
}

bool Marker(const std::string& key, int k) {
    if (!Break(key)) return false;
    void* const box = BoxOf(key);
    SB::RepairState repair{};
    if (!box || !SB::ReadRepairState(box, repair)) return false;
    repair.minigame = 100 + k;
    return SB::WriteRepairState(box, repair);
}

bool MarkerSeen(const std::string& key, int k) {
    const Values v = ReadValues(key);
    return v.found && v.broken && v.minigame == 100 + k;
}

Passes ReadPasses() {
    return {coop::serverbox_sync::DevPasses(), coop::server_upgrade_sync::DevPasses(),
            coop::floppy_slot_sync::dev::Sweeps()};
}

bool AwaitPasses(const Passes& since) {
    return TU::Poll("a whole pass of the three lanes", 60, [&since] {
        const Passes now = ReadPasses();
        return now.state > since.state && now.upgrade > since.upgrade && now.disc > since.disc;
    });
}

bool Spot(float side, ue_wrap::FVector& at) {
    void* const player = coop::players::Registry::Get().Local();
    ue_wrap::FVector here;
    if (!player || !E::TryGetActorLocation(player, here)) return false;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(player);
    at = {here.X + fwd.X * kAheadCm - fwd.Y * side, here.Y + fwd.Y * kAheadCm + fwd.X * side, here.Z + kLiftCm};
    return true;
}

std::string SpawnErrorProp(const ue_wrap::FVector& at) {
    return KeyOfProp(coop::dev::coffee_drill::detail::SpawnProp(L"prop_C", at, kNoRow));
}

std::string SpawnDisc(const ue_wrap::FVector& at) {
    void* const cls = R::FindClass(kDiscClass);
    return KeyOfProp(cls ? E::SpawnActor(cls, at) : nullptr);
}

bool PropLive(const std::string& key) { return LiveProp(key) != nullptr; }

bool DestroyProp(const std::string& key) {
    void* const prop = LiveProp(key);
    return prop && E::DestroyActor(prop);
}

// As the wallbuilder's addWall spawns one: the tool's scale, shape and material written between begin and finish.
bool SpawnWall(const ue_wrap::FVector& at) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(kWallPath);
    if (!cls) return false;
    const ue_wrap::FRotator rot{0.f, 37.f, 0.f};
    const ue_wrap::FVector scale{2.f, 0.2f, 1.f};
    void* const wall = E::BeginDeferredSpawn(cls, at, rot, 1, &scale);
    if (!wall) return false;
    WriteInt(wall, L"shape", 0);
    WriteInt(wall, L"material", -1);
    return E::FinishDeferredSpawn(wall, at, rot, &scale);
}

int WallsNear(const ue_wrap::FVector& at) {
    struct Count {
        ue_wrap::FVector at;
        int n;
    } count{at, 0};
    void* const cls = OI::ClassByName(L"customWall_unfinished_C");
    if (cls)
        OI::ForEachInstance(cls, [](void* p, void* o, int32_t) {
            auto& c = *static_cast<Count*>(p);
            ue_wrap::FVector where{};
            if (!R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__") || !E::TryGetActorLocation(o, where)) return;
            const float dx = where.X - c.at.X, dy = where.Y - c.at.Y, dz = where.Z - c.at.Z;
            if (dx * dx + dy * dy + dz * dz < kWallNearCm * kWallNearCm) ++c.n;
        }, &count);
    return count.n;
}

bool Insert(const std::string& boxKey, const std::string& discKey) {
    void* const box = BoxOf(boxKey);
    void* const disc = LiveProp(discKey);
    if (!box || !disc || !SB::CallProcessFloppy(box, disc)) return false;
    const Values v = ReadValues(boxKey);
    return v.disc >= 0 && v.discKey == discKey;
}

bool Install(const std::string& boxKey) {
    int level = -1;
    bool held = false;
    TU::OnGT([&] {
        const Values v = ReadValues(boxKey);
        void* const player = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        if (!v.found || !player || !E::TryGetActorLocation(player, at)) return;
        level = v.upg;
        void* const prop = SB::SpawnUpgradeProp({at.X, at.Y, at.Z + 60.f});
        bool collected = false;
        held = prop && E::CallMainPlayerHoldObject(player, prop, collected) && collected;
    });
    if (!held || level < 0) return false;
    bool installed = false;
    const bool stood = TU::Poll("the upgrade to stand in the hand", 30, [&] {
        void* const player = coop::players::Registry::Get().Local();
        E::MainPlayerGrabState gs{};
        if (!player || !E::ReadMainPlayerGrabState(player, gs) || !gs.holdingActor ||
            !SB::IsUpgradeClass(R::ClassOf(gs.holdingActor)))
            return false;
        void* const box = BoxOf(boxKey);
        installed = box && SB::CallInstall(box, player, gs.holdingActor,
                                           ue_wrap::fname_utils::StringToFName(L"serverUpg_1")) &&
                    ReadValues(boxKey).upg == level + 1;
        return true;
    });
    return stood && installed;
}

std::vector<std::string> Args(const std::string& list) {
    std::vector<std::string> out;
    size_t from = 0;
    for (;;) {
        const size_t at = list.find(';', from);
        out.push_back(list.substr(from, at == std::string::npos ? std::string::npos : at - from));
        if (at == std::string::npos) return out;
        from = at + 1;
    }
}

std::string Field(const std::string& text, const char* name) {
    const std::string head = std::string(" ") + name + "=";
    const size_t at = text.find(head);
    if (at == std::string::npos) return {};
    const size_t from = at + head.size();
    return text.substr(from, text.find(' ', from) - from);
}

std::string At(const ue_wrap::FVector& v) { return TU::Text("%.0f;%.0f;%.0f", v.X, v.Y, v.Z); }

ue_wrap::FVector AtOf(const std::vector<std::string>& args, size_t from) {
    ue_wrap::FVector v{};
    if (from + 2 < args.size()) {
        v.X = static_cast<float>(std::atof(args[from].c_str()));
        v.Y = static_cast<float>(std::atof(args[from + 1].c_str()));
        v.Z = static_cast<float>(std::atof(args[from + 2].c_str()));
    }
    return v;
}

}  // namespace coop::dev::dish_server_drill::repair
