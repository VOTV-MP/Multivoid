// src/coop/dev/small_things_props.cpp -- small_things_drill's stages about one prop: bait, davy, dart, cook, debris, mynet.

#include "small_things_kit.h"

#include "coop/commands/command_sync.h"
#include "coop/dev/drill_hold.h"
#include "coop/element/element.h"
#include "coop/element/registry.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_act_families.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/player_grab.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/door_box.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/world/world_singleton.h"

#include <algorithm>
#include <cwchar>
#include <map>

namespace coop::dev::small_things {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace PF = coop::prop_act_families;
namespace R  = ue_wrap::reflection;
using ue_wrap::FVector;

bool StandByGuest(const wchar_t* path, float ahead, std::string& why, float up = 0.f) {
    FVector at{};
    if (ByGuest(ahead, 0.f, at)) {
        at.Z += up;
        if (Stand(path, at)) return true;
    }
    why = "the host could not stand " + Narrow(path);
    return false;
}

std::string Unnamed(const std::vector<Born>& born) {
    for (const Born& b : born)
        if (!b.eid) return " unnamed:" + Narrow(b.cls);
    return {};
}

// The toolgun's food cooker at one thing, as a press of the gun that struck it runs it.
bool PressCooker(void* gun, void* thing) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/tool_foodCook.tool_foodCook_C");
    FVector at{};
    if (!gun || !cls || !thing || !Put(gun, L"player", Me()) || !E::TryGetActorLocation(thing, at) ||
        !ue_wrap::hit_result::WriteField(gun, L"outHit", thing, E::RootComponentOf(thing), at))
        return false;
    void* const tool = E::SpawnActor(cls, at);
    ue_wrap::ParamFrame f(tool ? R::FindDispatchFunctionCached(R::ClassOf(tool), L"init") : nullptr);
    return f.valid() && f.Set<void*>(L"toolgun", gun) && ue_wrap::Call(tool, f);
}

// HOST: slot 1's right to the Sandbox menu.
void GrantSandbox(bool on) {
    namespace G = coop::permissions::grants;
    const coop::roster_ledger::Row& row = coop::roster_ledger::Get(1);
    if (!row.occupied()) return;
    const std::string node = G::kProjected[static_cast<size_t>(G::Projected::SandboxMenu)].node;
    const std::string head = "mv user #" + std::to_string(row.playerNo) + " permission ";
    coop::command_sync::Submit(on ? head + "set " + node + " true" : head + "unset " + node);
}

// ---- bait: a bought box of baits, opened ----

bool StandBox(std::string& why) { return StandByGuest(L"/Game/objects/prop_ubaitBox.prop_ubaitBox_C", 120.f, why); }
bool OpenBox(std::string& why) {
    why = "the box's action did not run";
    return Use(Thing(0), 4);
}
std::vector<Born> Baits() {
    std::vector<Born> all = NewProps(600.f);
    std::erase_if(all, [](const Born& b) { return b.cls.rfind(L"prop_fishbait_ultra_", 0) != 0; });
    return all;
}
std::string ReadBaits() { return Line(Baits()) + (Thing(0) ? " box" : " nobox"); }
std::string MissingBaits() {
    const std::vector<Born> b = Baits();
    return (b.size() == 4 ? "" : " baits=" + std::to_string(b.size())) + Unnamed(b) + (Thing(0) ? " box-stands" : "");
}

// ---- davy: the drowned locker, whose opening drops bones ----

// The level's own, or where its link did not come up, the shut locker nearest its bones' spawner, linked here as the level has it.
void* DavyLocker() {
    const std::vector<void*> lockers = OfKind(L"locker_C"), bones = OfKind(L"batchSpawner_waterlocker_C");
    for (void* const l : lockers) {
        void* const t = Ref(l, L"triggerOnOpen");
        if (t && R::NameStartsWith(R::NameOf(R::ClassOf(t)), L"batchSpawner_waterlocker")) return l;
    }
    FVector at{}, p{};
    void* best = nullptr;
    float cm = 1e9f;
    if (!bones.empty() && E::TryGetActorLocation(bones[0], at))
        for (void* const l : lockers)
            if (E::TryGetActorLocation(l, p) && Apart(p, at) < cm) cm = Apart(p, at), best = l;
    UE_LOGI("[SMALL-DRILL] %d lockers, %d spawners of bones, none linked; the nearest is %.0f cm off", static_cast<int>(lockers.size()),
            static_cast<int>(bones.size()), cm);
    return best && Put<void*>(best, L"triggerOnOpen", bones[0]) ? best : nullptr;
}
ue_wrap::CachedObjRef g_locker;
uint64_t g_refusedBefore = 0;

bool FindLocker(std::string& why) {
    g_locker.Set(DavyLocker());
    // Its boards, where the save's links came up, are let be on both peers: prying them off is not what is measured.
    if (g_locker.Get()) return Put(g_locker.Get(), L"blockedBy", 0);
    why = "no locker here drops bones on its opening";
    return false;
}
bool GoToLocker(std::string& why) {
    FVector at{};
    if (!FindLocker(why)) return false;
    g_refusedBefore = coop::spawn_authority::RefusalCount("waterlockerSpawner.runTrigger");
    if (E::TryGetActorLocation(g_locker.Get(), at)) Go(FVector{at.X + 120.f, at.Y, at.Z + 100.f});
    return true;
}
bool OpenLocker(std::string& why) {
    void* const l = g_locker.Get();
    bool open = true;
    why = "the locker's action did not run, or it stood open";
    return l && ue_wrap::door_box::TryReadOpened(l, open) && !open &&
           ue_wrap::door_box::CallAction(l, Me(), ue_wrap::door_box::kToggleAction);
}
std::vector<Born> Bones() {
    FVector at{};
    if (void* const l = g_locker.Get()) E::TryGetActorLocation(l, at);
    MarkAround(at);
    return NewProps(1500.f);
}
std::string ReadBones() {
    bool open = false;
    if (void* const l = g_locker.Get()) ue_wrap::door_box::TryReadOpened(l, open);
    return Line(Bones()) + (open ? " open" : " shut");
}
std::string MissingBones() {
    const std::vector<Born> b = Bones();
    std::string out = b.empty() ? " bones" : Unnamed(b);
    if (IsGuest() && coop::spawn_authority::RefusalCount("waterlockerSpawner.runTrigger") == g_refusedBefore) out += " refusal";
    return out;
}

// ---- dart: a nerf gun's dart, which its gun gives five minutes ----

constexpr float kDartLifeS = 300.f;
int g_fungun = -1;

bool TakeNerf(std::string& why) {
    coop::dev::drill_hold::Hold(ue_wrap::world_singleton::Gamemode(), L"unlockFungunsInStory", g_fungun, -1, "[SMALL-DRILL]");
    return TakeInHand(L"prop_funGun_nerfgun_C", L"/Game/objects/prop_funGun_nerfgun.prop_funGun_nerfgun_C", why);
}
bool FireNerf(std::string& why) {
    void* const gun = Held();
    int32_t mag = 0;
    why = "the nerf gun did not fire";
    return gun && R::NameEquals(R::NameOf(R::ClassOf(gun)), L"prop_funGun_nerfgun_C") && Get(gun, L"maxMagazine_primary", mag) &&
           Put(gun, L"ammo_primary", (std::max)(mag, 1)) && Put(gun, L"reload_primary", 0.f) &&
           CallWithMe(gun, L"playerHandUse_LMB") && CallWithMe(gun, L"playerHandRelease_LMB");
}
std::vector<Born> Darts() {
    std::vector<Born> all = NewProps(20000.f);
    std::erase_if(all, [](const Born& b) { return _wcsicmp(ue_wrap::prop::GetPropNameString(b.actor).c_str(), L"nerfdart") != 0; });
    return all;
}
std::string ReadDarts() { return Line(Darts()); }
std::string MissingDart() {
    const std::vector<Born> d = Darts();
    if (d.size() != 1) return " darts=" + std::to_string(d.size());
    const float left = E::ActorLifeSpanLeft(d[0].actor);
    UE_LOGI("[SMALL-DRILL] the dart %u here has %.1f s left", d[0].eid, left);
    if (!IsGuest() && !(left > 0.f && left <= kDartLifeS)) return " life";
    return Unnamed(d);
}
// The five minutes are the game's own number, read above; the end itself is not waited out whole.
bool ShortenDart(std::string& why) {
    const std::vector<Born> d = Darts();
    why = "the host holds no dart to end";
    return d.size() == 1 && E::SetActorLifeSpan(d[0].actor, 2.f);
}
std::string MissingEnd() { return Darts().empty() ? "" : " dart-stands"; }
void PutNerfAway() {
    if (!IsGuest()) return;
    EmptyHand();
    coop::dev::drill_hold::Put(ue_wrap::world_singleton::Gamemode(), L"unlockFungunsInStory", g_fungun, "[SMALL-DRILL]");
}

// ---- cook: the toolgun's food cooker ----

bool StandRaw(std::string& why) {
    GrantSandbox(true);
    return StandByGuest(L"/Game/objects/prop_cookingFood_shrimp1.prop_cookingFood_shrimp1_C", 90.f, why);   // near: a wall may stand further off where the guest woke
}
bool TakeGun(std::string& why) { return TakeInHand(L"prop_toolgun_C", L"/Game/objects/prop_toolgun.prop_toolgun_C", why); }
bool Cook(std::string& why) {
    why = "the food cooker did not run";
    return Held() && Thing(0) && PressCooker(Held(), Thing(0));
}
std::string ReadDish() { return Line(NewProps(600.f)) + (Thing(0) ? " raw" : " noraw"); }
std::string MissingDish() {
    const std::vector<Born> d = NewProps(600.f);
    return (d.size() == 1 ? "" : " dishes=" + std::to_string(d.size())) + Unnamed(d) + (Thing(0) ? " raw-stands" : "");
}
void PutGunAway() {
    if (IsGuest()) EmptyHand();
    else GrantSandbox(false);
}

// ---- debris: a blast's burning pieces ----

constexpr int kPieces = 3;
struct Piece {
    R::SlotId slot;
    uint32_t eid = 0;
    uint64_t born = 0, gone = 0;
    float life = 0.f;
};
std::map<void*, Piece> g_pieces;
std::vector<Piece> g_ended;

bool ForgetPieces(std::string&) {
    g_pieces.clear();
    g_ended.clear();
    return true;
}
bool Burst(std::string& why) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/misc/explosion.explosion_C");
    FVector at{};
    why = "the blast was not born";
    return cls && ByGuest(500.f, 0.f, at) && E::SpawnActor(cls, {at.X, at.Y, at.Z + 80.f}, false, [](void*, void* a) {
        Put(a, L"debris", static_cast<int32_t>(kPieces));
        Put(a, L"debrisForce", 150.f);
        Put(a, L"radius", 1.f);
        Put(a, L"damage", 0.f);
        Put(a, L"force", 0.f);
    });
}
void WatchPieces() {
    const uint64_t now = Now();
    static uint64_t s_next = 0;
    if (now < s_next) return;
    s_next = now + 100;
    for (void* const o : Live(L"burningDebris_C")) {
        Piece& p = g_pieces[o];
        const R::SlotId slot = R::SlotOf(o);
        if (!(p.slot == slot)) {
            if (p.slot.Valid() && !p.gone) p.gone = now, g_ended.push_back(p);
            p = Piece{slot, 0, now, 0, 0.f};
        }
        const EL::ElementId eid = EL::Registry::Get().EidForActor(o);
        if (eid != EL::kInvalidId) p.eid = static_cast<uint32_t>(eid);
        if (now - p.born > 1500) p.life = (std::max)(p.life, E::ActorLifeSpanLeft(o));
    }
    for (auto& [o, p] : g_pieces)
        if (!p.gone && !R::IsLiveAt(o, p.slot)) p.gone = now, g_ended.push_back(p);
}
// The pieces that ended here, by id, and how many still burn.
std::string ReadPieces() {
    std::vector<uint32_t> ids;
    for (const Piece& p : g_ended) ids.push_back(p.eid);
    std::sort(ids.begin(), ids.end());
    size_t burning = 0;
    for (const auto& [o, p] : g_pieces) burning += p.gone ? 0 : 1;
    std::string s = "ended";
    for (const uint32_t id : ids) s += " " + std::to_string(id);
    return s + " burning " + std::to_string(burning);
}
std::string MissingPieces() {
    std::string out;
    size_t burning = 0;
    bool own = false;
    for (const auto& [o, p] : g_pieces) {
        burning += p.gone ? 0 : 1;
        own = own || (IsGuest() && p.life > 0.f);
        if (IsGuest() ? p.life > 0.f : p.life == 0.f && Now() - p.born > 1500 && !p.gone)
            UE_LOGI("[SMALL-DRILL] the piece %u here: %.1f s of a life of its own", p.eid, p.life);
    }
    if (g_ended.size() + burning != static_cast<size_t>(kPieces)) out += " pieces=" + std::to_string(g_ended.size() + burning);
    if (burning) out += " burning=" + std::to_string(burning);
    if (own) out += " own-life";
    return out;
}

// ---- mynet: a switched-off Mynet struck in a guest's hand ----

bool StandMynet(std::string& why) {
    return StandByGuest(L"/Game/objects/prop_kerfurOmega_mynet.prop_kerfurOmega_mynet_C", 130.f, why, 40.f);
}
bool GripMynet(std::string& why) {
    why = "the guest's grip took no Mynet";
    return Thing(0) && ue_wrap::player_grab::PickUpIntoHand(Me(), Thing(0));
}
// The blow as the engine tells it to the body, hard enough to spark; the grip is a real one.
bool Strike(std::string& why) {
    void* const prop = Thing(0);
    FVector at{};
    why = "the Mynet's hit did not run";
    if (!prop || !E::TryGetActorLocation(prop, at)) return false;
    void* const body = E::RootComponentOf(prop);
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(prop),
        L"BndEvt__prop_kerfurOmega_mynet_StaticMesh_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature"));
    return f.valid() && f.Set<void*>(L"HitComponent", body) && f.Set<void*>(L"OtherActor", prop) && f.Set<void*>(L"OtherComp", body) &&
           f.Set<FVector>(L"NormalImpulse", FVector{0.f, 0.f, 3000.f}) &&
           ue_wrap::hit_result::Write(f, L"Hit", prop, body, {at.X + 10.f, at.Y, at.Z}) && ue_wrap::Call(prop, f);
}
bool SparkState(uint8_t (&buf)[PF::kMaxStateBytes], uint8_t& len) {
    void* const prop = Thing(0);
    const PF::Family* const f = prop ? PF::StateFamilyOf(prop) : nullptr;
    return f && f->read(prop, buf, len);
}
// The kind and the count of bursts: the struck point behind them is kept by the host alone, a viewer gets it with the burst.
std::string ReadSparks() {
    uint8_t buf[PF::kMaxStateBytes] = {};
    uint8_t len = 0;
    if (!SparkState(buf, len) || len < 2) return "none";
    return "kind " + std::to_string(buf[0]) + " bursts " + std::to_string(buf[1]);
}
std::string MissingSparks() {
    uint8_t buf[PF::kMaxStateBytes] = {};
    uint8_t len = 0;
    if (!SparkState(buf, len) || len < 2) return " state";
    return buf[1] ? "" : " sparks";
}
void LetMynetGo() {
    if (IsGuest() && Thing(0)) E::ReleaseMainPlayerGrabIfHolding(Me(), Thing(0));
}

}  // namespace

const std::vector<Part>& PropParts() {
    static const std::vector<Part> parts = {
        {"bait", true, false, &StandBox, nullptr, &OpenBox, &ReadBaits, &MissingBaits},
        {"davy", true, false, &FindLocker, &GoToLocker, &OpenLocker, &ReadBones, &MissingBones, nullptr, [] { if (IsGuest()) GoHome(); }},
        {"dart", true, false, nullptr, &TakeNerf, &FireNerf, &ReadDarts, &MissingDart},
        {"dart", false, true, nullptr, nullptr, &ShortenDart, &ReadDarts, &MissingEnd, nullptr, &PutNerfAway},
        {"cook", true, false, &StandRaw, &TakeGun, &Cook, &ReadDish, &MissingDish, nullptr, &PutGunAway},
        {"debris", false, false, &ForgetPieces, &ForgetPieces, &Burst, &ReadPieces, &MissingPieces, &WatchPieces, nullptr, 26},
        {"mynet", true, false, &StandMynet, &GripMynet, &Strike, &ReadSparks, &MissingSparks, nullptr, &LetMynetGo},
    };
    return parts;
}

}  // namespace coop::dev::small_things
