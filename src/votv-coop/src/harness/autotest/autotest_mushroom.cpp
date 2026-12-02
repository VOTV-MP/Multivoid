// harness/autotest/autotest_mushroom.cpp -- TEST-ONLY: the mushrooms on two peers, the host's alone.
// Legs, each through the game's own classes: (1-3) a mushroomSpawner_C named by a list_shrooms row makes the host's wild
// mushroom, which stands on the client once; the client picks it up; the client's own spawner makes nothing. (4) the
// white mushroom prop_food_mushroom7_C crosses as any prop, only the host's copy keeps its puffball timer, and its
// Transform makes a mature puffball that stands on the client once, the white mushroom gone. (5, 6) a spore's hit on
// grass, dirt or gravel plants a growingPlant_shroom_7_C, the one way a puffball's spores plant: each peer runs the
// spore's hit event on traced ground with its physical material. The host's plant stands on the client; a client's hit
// plants nothing on either peer. A FAIL rests on a cause at a synchronous call's return (a count, a spawn_authority
// refusal counter, a duplicate that arrived) and is said at once; an arrival (a birth, a state, an end) is the event
// that passes, and a lapse of its bound, or a missing precondition, says INVALID. The host says PASS.
// Gated by VOTVCOOP_RUN_MUSHROOM; the folder is VOTVCOOP_CAN_DIR. Reds, on the client: mushroom_red=no_spawner_row
// (leg 3 says FAIL) and no_spore_row (leg 6 says FAIL).

#include "harness/autotest.h"
#include "harness/autotest/peer_signal.h"

#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_food_sync.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/spawn_authority.h"
#include "ue_wrap/actors/food.h"
#include "ue_wrap/actors/growing_plant.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/data_table.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace harness::autotest {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace GP = ue_wrap::growing_plant;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
using PS::Await;
using PS::AwaitText;
using PS::Mark;
using PS::WaitFor;

constexpr const char* kTag = "mushroom";
constexpr const char* kSpawnerTag = "mushroomSpawner.Spawn";        // spawn_authority's rows
constexpr const char* kSporeTag = "mushroomSpore.SphereHit";
constexpr int kArrivalBound = 20;   // seconds a peer's births, states and ends have to cross: a lapse is INVALID
int g_held = 0;   // the checks this peer judged that held

template <class Fn>
void OnGameThread(Fn&& fn) {
    ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); });
}

// True when the check held. One that fails says the verdict now and the caller ends its run. A FAIL rests on an event that shows
// its cause (a count at a synchronous call's return, a refusal counter, a duplicate that arrived), never on a bound.
bool Check(bool ok, const std::string& what) {
    if (ok) {
        ++g_held;
        UE_LOGI("mushroom: PASS %hs", what.c_str());
        return true;
    }
    UE_LOGW("mushroom: FAIL %hs", what.c_str());
    RV::Say(kTag, RV::Outcome::Fail, "%s", what.c_str());
    return false;
}

// A leg that cannot run measures nothing: INVALID, and the caller ends its run.
void Invalid(const std::string& why) { RV::Say(kTag, RV::Outcome::Invalid, "%s", why.c_str()); }

// An arrival (a birth, a state, an end crossing from the other peer): the event passes, a lapse of the bound is INVALID.
// False when the verdict is said.
template <class Pred>
bool Arrives(const char* what, Pred pred, int seconds = kArrivalBound) {
    if (WaitFor(what, seconds, pred, false)) return true;
    Invalid(std::string("nothing arrived within the bound: ") + what);
    return false;
}

// This peer's count of the calls spawn_authority's row refused. Game thread inside.
uint64_t RefusalNow(const char* tag) {
    uint64_t n = 0;
    OnGameThread([&] { n = coop::spawn_authority::RefusalCount(tag); });
    return n;
}

std::string Narrow(const std::wstring& w) {
    std::string out;
    for (wchar_t c : w) out += (c > 0 && c < 128) ? static_cast<char>(c) : '?';
    return out;
}

std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

std::string FormatPoint(const ue_wrap::FVector& p) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "%.1f %.1f %.1f", p.X, p.Y, p.Z);
    return buf;
}

ue_wrap::FVector ParsePoint(const std::string& s) {
    ue_wrap::FVector p{};
    std::istringstream in(s);
    in >> p.X >> p.Y >> p.Z;
    return p;
}

// A point beside this peer's player: `ahead` cm along X and `up` cm above its centre.
bool Beside(float ahead, float up, ue_wrap::FVector& out) {
    bool ok = false;
    OnGameThread([&] {
        void* pawn = coop::players::Registry::Get().Local();
        ok = pawn && E::TryGetActorLocation(pawn, out);
    });
    out.X += ahead;
    out.Z += up;
    return ok;
}

void* ClassOf(const wchar_t* name, const wchar_t* path) {
    void* cls = R::FindClass(name);
    if (!cls && path) cls = ue_wrap::asset_load::LoadObjectByPath(path);
    return cls;
}

// ---- props near a point ----

struct NearProp {
    void* actor;
    std::string key, cls;
    ue_wrap::FVector at;
};

struct NearScan {
    ue_wrap::FVector at;
    float radius;
    const wchar_t* onlyClass;  // null: every keyed prop class
    std::vector<NearProp>* out;
};

// Every keyed prop within `radius` of `at`, of `onlyClass` or of any prop class. Game thread.
std::vector<NearProp> PropsNear(const ue_wrap::FVector& at, float radius, const wchar_t* onlyClass = nullptr) {
    std::vector<NearProp> out;
    NearScan scan{at, radius, onlyClass, &out};
    std::vector<void*> classes;
    ue_wrap::object_index::ForEachClass([](void* c, void* cls, void*) {
        static_cast<std::vector<void*>*>(c)->push_back(cls);
    }, &classes);
    for (void* cls : classes) {
        if (ue_wrap::prop::KeyFieldOf(cls) != ue_wrap::prop::KeyField::Prop) continue;
        if (onlyClass && R::ToString(R::NameOf(cls)) != onlyClass) continue;
        ue_wrap::object_index::ForEachInstance(cls, [](void* c, void* obj, int32_t) {
            auto* s = static_cast<NearScan*>(c);
            if (R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
            ue_wrap::FVector p{};
            if (!E::TryGetActorLocation(obj, p) || Dist(p, s->at) > s->radius) return;
            s->out->push_back({obj, Narrow(ue_wrap::prop::GetKeyString(obj)), Narrow(R::ClassNameOf(obj)), p});
        }, &scan);
    }
    return out;
}

std::set<std::string> KeysOf(const std::vector<NearProp>& props) {
    std::set<std::string> keys;
    for (const NearProp& p : props) keys.insert(p.key);
    return keys;
}

// The props near `at` that were not there before (by key).
std::vector<NearProp> NewSince(const std::set<std::string>& before, const ue_wrap::FVector& at, float radius) {
    std::vector<NearProp> out;
    OnGameThread([&] {
        for (NearProp& p : PropsNear(at, radius))
            if (!before.count(p.key)) out.push_back(p);
    });
    return out;
}

std::set<std::string> KeysNear(const ue_wrap::FVector& at, float radius) {
    std::set<std::string> keys;
    OnGameThread([&] { keys = KeysOf(PropsNear(at, radius)); });
    return keys;
}

// How many props of class `cls` stand within `radius` of `at`: one, or a duplicate.
int CopiesNear(const std::string& cls, const ue_wrap::FVector& at, float radius) {
    int n = 0;
    OnGameThread([&] {
        const std::wstring wc = Widen(cls);
        for (const NearProp& p : PropsNear(at, radius, wc.c_str())) n += (p.cls == cls) ? 1 : 0;
    });
    return n;
}

bool HasKey(const std::string& key) {
    bool there = false;
    OnGameThread([&] { there = coop::prop_key_index::Find(Widen(key)) != nullptr; });
    return there;
}

// ---- the game's own mushroom makers ----

// The list_shrooms row's prop name the master hands its spawners (struct_shroom.prop); "" when it does not read.
std::wstring FirstShroomProp() {
    std::wstring out;
    OnGameThread([&] {
        void* table = R::FindObject(L"list_shrooms", L"DataTable");
        void* rs = table ? ue_wrap::data_table::RowStruct(table) : nullptr;
        const int32_t off = rs ? R::FindPropertyOffsetByPrefix(rs, L"prop_") : -1;
        std::vector<ue_wrap::data_table::RowRef> rows;
        if (off < 0 || !ue_wrap::data_table::Rows(table, rows, "mushroom")) return;
        for (const auto& r : rows) {
            const auto* name = reinterpret_cast<const R::FName*>(r.row + off);
            const std::wstring s = R::ToString(*name);
            if (!s.empty() && s != L"None") {
                out = s;
                return;
            }
        }
    });
    return out;
}

// A mushroomSpawner_C at `at`, named `prop` and not waiting to be unseen, and its Spawn: what the master's children
// run when their timer fires. True when the call dispatched.
bool RunSpawner(const ue_wrap::FVector& at, const std::wstring& prop) {
    bool ok = false;
    OnGameThread([&] {
        void* cls = ClassOf(L"mushroomSpawner_C", L"/Game/objects/mushroomSpawner.mushroomSpawner_C");
        void* sp = cls ? E::SpawnActor(cls, at) : nullptr;
        if (!sp) return;
        const int32_t offName = R::FindPropertyOffset(cls, L"Name");
        int32_t offRendered = -1;
        uint8_t mask = 0;
        if (offName < 0 || !R::FindBoolProperty(cls, L"useRendered", offRendered, mask)) return;
        *reinterpret_cast<R::FName*>(static_cast<uint8_t*>(sp) + offName) = ue_wrap::fname_utils::StringToFName(prop);
        static_cast<uint8_t*>(sp)[offRendered] &= static_cast<uint8_t>(~mask);
        ok = ue_wrap::component_calls::CallParamlessNamed(sp, L"Spawn");
    });
    return ok;
}

void* SpawnAt(const wchar_t* name, const wchar_t* path, const ue_wrap::FVector& at) {
    void* out = nullptr;
    OnGameThread([&] {
        void* cls = ClassOf(name, path);
        out = cls ? E::SpawnActor(cls, at) : nullptr;
    });
    return out;
}

// ---- mushroom plants ----

// Ground a spore can plant on, near this peer's player: the first point, out from it in rings of 5 m to 60 m, whose
// downward trace lands on grass, dirt or gravel (mushroomSpore_C's own list). False when none is in reach.
bool PlantableGround(ue_wrap::FVector& out, ue_wrap::trace::Hit* ground = nullptr) {
    bool found = false;
    OnGameThread([&] {
        void* pawn = coop::players::Registry::Get().Local();
        ue_wrap::FVector me{};
        if (!pawn || !E::TryGetActorLocation(pawn, me)) return;
        for (int ring = 1; ring <= 12 && !found; ++ring) {
            for (int dir = 0; dir < 16 && !found; ++dir) {
                const float a = 6.2831853f * static_cast<float>(dir) / 16.f;
                const float r = 500.f * static_cast<float>(ring);
                const ue_wrap::FVector top{me.X + r * std::cos(a), me.Y + r * std::sin(a), me.Z + 3000.f};
                const ue_wrap::FVector bottom{top.X, top.Y, me.Z - 3000.f};
                ue_wrap::trace::Hit hit;
                if (!ue_wrap::trace::LineHitStatDyn(pawn, top, bottom, &hit) || !hit.blocked || !hit.physMaterial) continue;
                const std::wstring mat = R::ToString(R::NameOf(hit.physMaterial));
                if (mat == L"grass" || mat == L"dirt" || mat == L"gravel") {
                    out = hit.point;
                    if (ground) *ground = hit;
                    found = true;
                    UE_LOGI("mushroom: plantable ground (%ls) at %.0f %.0f %.0f, %.0f m out", mat.c_str(), out.X, out.Y,
                            out.Z, r / 100.f);
                }
            }
        }
    });
    return found;
}

std::set<std::string> ShroomPlants() {
    std::set<std::string> keys;
    OnGameThread([&] {
        std::vector<void*> plants;
        GP::List(plants);
        for (void* p : plants)
            if (R::ClassNameOf(p) == L"growingPlant_shroom_7_C") keys.insert(Narrow(GP::Key(p)));
    });
    return keys;
}

std::string Join(const std::set<std::string>& keys) {
    std::string out;
    for (const std::string& k : keys) out += (out.empty() ? "" : ",") + k;
    return out.empty() ? "none" : out;
}

std::set<std::string> Split(const std::string& s) {
    std::set<std::string> out;
    if (s == "none") return out;
    std::stringstream in(s);
    std::string k;
    while (std::getline(in, k, ',')) out.insert(k);
    return out;
}

// The mushroom plants that stand now and did not in `before`.
std::set<std::string> NewPlants(const std::set<std::string>& before) {
    std::set<std::string> fresh;
    for (const std::string& k : ShroomPlants())
        if (!before.count(k)) fresh.insert(k);
    return fresh;
}

// A mushroomSpore_C over the traced ground, and its own hit event with a hit on that ground's component and
// physical material: the body a spore's landing runs. True when the call dispatched (a client's is refused inside).
bool SporeHit() {
    ue_wrap::FVector at{};
    ue_wrap::trace::Hit ground;
    if (!PlantableGround(at, &ground) || !ground.actor || !ground.component) return false;
    bool ok = false;
    OnGameThread([&] {
        void* cls = R::FindClass(L"mushroomSpore_C");
        void* spore = cls ? E::SpawnActor(cls, {at.X, at.Y, at.Z + 30.f}) : nullptr;
        void* fn = spore ? R::FindDispatchFunctionCached(cls,
                               L"BndEvt__mushroomSpore_Sphere_K2Node_ComponentBoundEvent_0_ComponentHitSignature__DelegateSignature")
                         : nullptr;
        if (!fn) return;
        ue_wrap::ParamFrame f(fn);
        if (!f.valid() || !f.Set<void*>(L"OtherActor", ground.actor) || !f.Set<void*>(L"OtherComp", ground.component))
            return;
        f.Set<ue_wrap::FVector>(L"NormalImpulse", ue_wrap::FVector{0.f, 0.f, 1.f});
        if (!ue_wrap::hit_result::Write(f, L"Hit", ground.actor, ground.component, at, ground.physMaterial)) return;
        ok = ue_wrap::Call(spore, f);
    });
    UE_LOGI("mushroom: a spore's own hit on the traced ground %hs", ok ? "dispatched" : "NOT dispatched");
    return ok;
}

// ---- the picker ----

// This client's one press on the mushroom: its hand holds it (the event that passes), or the host's act judge refused it (the
// cause that fails, counted by prop_act_request); a lapse of the bound is INVALID. False when the verdict is said.
bool PickUp(const std::string& key) {
    namespace PA = coop::prop_act_request::dev;
    const auto refusals = [] {
        uint32_t n = 0;
        for (uint8_t r = 1; r < coop::net::kPropActReasons; ++r) n += PA::RefusedCount(static_cast<coop::net::PropActReason>(r));
        return n;
    };
    uint32_t was = 0;
    bool pressed = false;
    OnGameThread([&] {
        was = refusals();
        void* player = coop::players::Registry::Get().Local();
        void* prop = coop::prop_key_index::Find(Widen(key));
        bool collected = false;
        pressed = player && prop && E::CallMainPlayerHoldObject(player, prop, collected);
    });
    if (!pressed) {
        Invalid("2: the press on the host's mushroom did not run (no player, no copy, or no hold call)");
        return false;
    }
    int outcome = 0;
    const bool decided = WaitFor("the mushroom in the hand", kArrivalBound, [&] {
        OnGameThread([&] {
            if (refusals() > was) outcome = 2;
            else if (coop::hand_item::LocalHandActor() != nullptr) outcome = 1;
        });
        return outcome != 0;
    }, false);
    if (outcome == 2) return Check(false, "2: the host refused the client's pickup of its mushroom");
    if (!decided) {
        Invalid("2: the client's hand held nothing and no refusal came after its press");
        return false;
    }
    return Check(true, "2: the client's player picked the host's mushroom up");
}

// ---- readiness ----

bool WaitHostReady() {
    return WaitFor("the host's player and a settled world", 240, [&] {
        bool ok = false;
        OnGameThread([&] {
            ok = coop::players::Registry::Get().Local() && coop::host_world_settle::Settled() &&
                 ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
        });
        return ok;
    });
}

bool WaitClientReady() {
    return WaitFor("the client's world and the host's puppet", 240, [&] {
        bool ok = false;
        OnGameThread([&] {
            coop::RemotePlayer* puppet = coop::players::Registry::Get().Puppet(0);
            ok = coop::players::Registry::Get().Local() && puppet && puppet->valid() && coop::net_pump::HasAnnouncedWorldReady() &&
                 coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && coop::net_pump::IsWorldSettled() &&
                 coop::join_membership_sweep::HasLoadTailQuiesced();
        });
        return ok;
    });
}

// ---- the two roles ----

void RunHost() {
    if (!WaitHostReady()) return;
    if (!Await("client_ready")) return;

    // 1. The host's wild mushroom: the spawner's Spawn is synchronous, so the prop is counted the moment its key is minted.
    const std::wstring prop = FirstShroomProp();
    UE_LOGI("mushroom: the first list_shrooms prop is '%ls'", prop.c_str());
    ue_wrap::FVector at{};
    if (prop.empty() || !Beside(150.f, 0.f, at)) {
        Invalid("1: no list_shrooms prop or no host player");
        return;
    }
    const std::set<std::string> beforeWild = KeysNear(at, 150.f);
    if (!RunSpawner(at, prop)) {
        Invalid("1: the host's mushroom spawner did not run its Spawn (no class, no spawn, or no dispatch)");
        return;
    }
    std::vector<NearProp> wild;
    if (!Arrives("the host's wild mushroom", [&] {
            wild = NewSince(beforeWild, at, 150.f);
            return !wild.empty() && !wild[0].key.empty();
        }))
        return;
    if (!Check(wild.size() == 1, "1: the host's spawner made one mushroom (" + std::to_string(wild.size()) + ")")) return;
    const std::string wildKey = wild[0].key, wildCls = wild[0].cls, wildAt = FormatPoint(wild[0].at);
    UE_LOGI("mushroom: the host's wild mushroom %hs %hs at %hs", wildCls.c_str(), wildKey.c_str(), wildAt.c_str());
    Mark("wild", wildKey + "|" + wildCls + "|" + wildAt);
    if (!Await("wild_seen")) return;

    // 2. The client picks it up: it leaves the host's world (the client says FAIL if its pickup was refused).
    if (!Await("wild_picked")) return;
    if (!Arrives("the picked mushroom gone from the host", [&] { return !HasKey(wildKey); })) return;
    Check(true, "2: the client's pickup took the host's mushroom out of the world");
    // Every keyed prop the host holds before the client's spawner runs: what the client's call could add.
    std::set<std::string> beforeClientSpawn;
    OnGameThread([&] { beforeClientSpawn = KeysOf(PropsNear(at, 1.0e7f)); });
    Mark("wild_gone_seen");

    // 3. The client's own spawner: the client says FAIL unless its gate refused the call and nothing was born; with nothing
    // born there is nothing to cross, so the host reads once.
    std::string clientSpot;
    if (!AwaitText("client_spawner", clientSpot)) return;
    {
        const ue_wrap::FVector cAt = ParsePoint(clientSpot);
        if (!Check(NewSince(beforeClientSpawn, cAt, 150.f).empty(), "3: the client's own spawner made nothing on the host")) return;
    }
    Mark("client_spawner_seen");

    // 4. The white mushroom crosses, its timer is the host's alone; its Transform makes a mature puffball the client sees.
    ue_wrap::FVector gAt{};
    if (!Beside(-150.f, 0.f, gAt)) {
        Invalid("4: no host player to stand the white mushroom beside");
        return;
    }
    ue_wrap::CachedObjRef young;
    void* made = SpawnAt(L"prop_food_mushroom7_C", L"/Game/objects/prop_food_mushroom7.prop_food_mushroom7_C", gAt);
    OnGameThread([&] { young.Set(made); });
    bool hostArmed = false;
    std::string youngKey;
    OnGameThread([&] {
        if (void* p = young.Get()) {
            hostArmed = ue_wrap::food::PuffballTransformArmed(p);
            youngKey = Narrow(ue_wrap::prop::GetKeyString(p));
        }
    });
    if (youngKey.empty() || !hostArmed) {
        Invalid("4: the host's white mushroom did not stand with its own puffball timer set (the game's BeginPlay)");
        return;
    }
    Mark("young", youngKey);
    if (!Await("young_seen")) return;
    constexpr float kAnywhere = 1.0e7f;  // the mushroom falls before it turns: the puffball is found by class
    std::set<std::string> beforePuff;
    OnGameThread([&] { beforePuff = KeysOf(PropsNear(gAt, kAnywhere, L"prop_puffballMature_C")); });
    bool turned = false;
    for (int i = 0; i < 400 && !turned; ++i) {
        OnGameThread([&] {
            void* p = young.Get();
            if (p) ue_wrap::component_calls::CallParamlessNamed(p, L"Transform");
            turned = young.Get() == nullptr;
        });
    }
    if (!turned) {
        Invalid("4: the white mushroom's own Transform did not turn it in 400 calls");
        return;
    }
    std::vector<NearProp> puffs;
    if (!Arrives("the host's mature puffball", [&] {
            puffs.clear();
            OnGameThread([&] {
                for (NearProp& p : PropsNear(gAt, kAnywhere, L"prop_puffballMature_C"))
                    if (!beforePuff.count(p.key)) puffs.push_back(p);
            });
            return !puffs.empty();
        }))
        return;
    if (!Check(puffs.size() == 1, "4: the Transform made one mature puffball (" + std::to_string(puffs.size()) + ")")) return;
    Mark("puffball", puffs[0].key + "|" + puffs[0].cls + "|" + FormatPoint(puffs[0].at));
    if (!Await("puffball_seen")) return;

    // 5. The host's spore hit: its body plants one mushroom plant, which stands on the client. The hit is synchronous; the plant is
    // the arrival.
    const std::set<std::string> beforeHit = ShroomPlants();
    if (!SporeHit()) {
        Invalid("5: the host's spore hit did not dispatch (no plantable ground, component or material, or no spore class)");
        return;
    }
    std::set<std::string> hit;
    if (!Arrives("the host's spore hit's plant", [&] { return !(hit = NewPlants(beforeHit)).empty(); })) return;
    if (!Check(hit.size() == 1, "5: the host's spore hit planted one mushroom plant (" + Join(hit) + ")")) return;
    Mark("host_plants", Join(hit));
    if (!Await("host_plants_seen")) return;

    // 6. The client's own spore hit: the client says FAIL unless its gate refused the body and no plant stood after the call. With
    // no plant made there is nothing to cross, so the host reads once.
    const std::set<std::string> plantsBefore = ShroomPlants();
    Mark("client_throw_go");
    if (!Await("client_threw")) return;
    const std::set<std::string> after = NewPlants(plantsBefore);
    if (!Check(after.empty(), "6: the client's own spore hit planted nothing on the host (" + Join(after) + ")")) return;
    Mark("host_done");
    if (!Await("client_done")) return;
    RV::Say(kTag, RV::Outcome::Pass,
            "the host's spawner, the client's pickup, the client's own spawner, the white mushroom and its puffball, the host's "
            "spore hit and the client's own spore hit held (%d checks on the host)", g_held);
}

void RunClient() {
    if (!WaitClientReady()) return;
    Mark("client_ready");

    // 1. The host's wild mushroom stands here, once.
    std::string wild;
    if (!AwaitText("wild", wild)) return;
    std::string wildKey, wildCls, wildAt;
    {
        std::stringstream in(wild);
        std::getline(in, wildKey, '|');
        std::getline(in, wildCls, '|');
        std::getline(in, wildAt, '|');
    }
    if (!Arrives("the host's wild mushroom here", [&] { return HasKey(wildKey); })) return;
    {
        const int copies = CopiesNear(wildCls, ParsePoint(wildAt), 100.f);
        if (!Check(copies == 1, "1: the host's wild mushroom stands on the client under its key, one copy (" +
                                    std::to_string(copies) + ")"))
            return;
    }
    Mark("wild_seen");

    // 2. This player picks it up.
    if (!PickUp(wildKey)) return;
    Mark("wild_picked");
    if (!Await("wild_gone_seen")) return;

    // 3. This peer's own spawner makes nothing here: its gate refuses the call (the cause), and the call is synchronous.
    const std::wstring prop = FirstShroomProp();
    ue_wrap::FVector at{};
    if (prop.empty() || !Beside(150.f, 0.f, at)) {
        Invalid("3: no list_shrooms prop or no client player");
        return;
    }
    {
        const std::set<std::string> before = KeysNear(at, 150.f);
        const uint64_t was = RefusalNow(kSpawnerTag);
        const bool ran = RunSpawner(at, prop);
        const uint64_t refused = RefusalNow(kSpawnerTag) - was;
        const std::vector<NearProp> fresh = NewSince(before, at, 150.f);
        if (refused == 0) {
            if (!ran) Invalid("3: the client's spawner call did not dispatch and the gate counted none");
            else Check(false, "3: the client's own spawner was not refused here (refused +0, " + std::to_string(fresh.size()) +
                                  " mushrooms made)");
            return;
        }
        if (!Check(fresh.empty(), "3: the client's own spawner was refused " + std::to_string(refused) + " time(s) and made nothing here (" +
                                      std::to_string(fresh.size()) + ")"))
            return;
        Mark("client_spawner", FormatPoint(at));
    }
    if (!Await("client_spawner_seen")) return;

    // 4. The host's white mushroom stands here once with its puffball timer cleared (only the host's turns); its mature
    // puffball is here, once, and the white mushroom is gone.
    std::string youngKey;
    if (!AwaitText("young", youngKey)) return;
    if (!Arrives("the host's white mushroom here", [&] { return HasKey(youngKey); })) return;
    {
        ue_wrap::FVector copyAt{};
        OnGameThread([&] {
            if (void* copy = coop::prop_key_index::Find(Widen(youngKey))) E::TryGetActorLocation(copy, copyAt);
        });
        const int copies = CopiesNear("prop_food_mushroom7_C", copyAt, 100.f);
        if (!Check(copies == 1, "4: the host's white mushroom stands on the client under its key, one copy (" +
                                    std::to_string(copies) + ")"))
            return;
        // The timer clears at the copy's BeginPlay (prop_food_sync's watch): the clear is the event, a failed clear the cause.
        const uint64_t failedWas = coop::props::prop_food_sync::GetPuffballClears().failed;
        int outcome = 0;
        const bool decided = WaitFor("the white mushroom's timer cleared here", kArrivalBound, [&] {
            OnGameThread([&] {
                void* copy = coop::prop_key_index::Find(Widen(youngKey));
                if (coop::props::prop_food_sync::GetPuffballClears().failed > failedWas) outcome = 2;
                else if (copy && !ue_wrap::food::PuffballTransformArmed(copy)) outcome = 1;
            });
            return outcome != 0;
        }, false);
        if (outcome == 2) {
            Check(false, "4: the white mushroom's puffball timer did not clear on the client");
            return;
        }
        if (!decided) {
            Invalid("4: the white mushroom's puffball timer was still set on the client at the bound");
            return;
        }
        Check(true, "4: the white mushroom's puffball timer is cleared on the client");
    }
    Mark("young_seen");
    std::string puff;
    if (!AwaitText("puffball", puff)) return;
    std::string puffKey, puffCls, puffAt;
    {
        std::stringstream in(puff);
        std::getline(in, puffKey, '|');
        std::getline(in, puffCls, '|');
        std::getline(in, puffAt, '|');
    }
    if (!Arrives("the host's mature puffball here", [&] { return HasKey(puffKey); })) return;
    if (!Check(CopiesNear(puffCls, ParsePoint(puffAt), 100.f) == 1,
               "4: the host's mature puffball stands on the client under its key, one copy"))
        return;
    if (!Arrives("the white mushroom gone from the client", [&] { return !HasKey(youngKey); })) return;
    Check(true, "4: the host's white mushroom is gone from the client once it turned");
    Mark("puffball_seen");

    // 5. The host's spore hit's plant stands here.
    std::string hostPlants;
    if (!AwaitText("host_plants", hostPlants)) return;
    const std::set<std::string> want = Split(hostPlants);
    if (!Arrives("the host's mushroom plants here", [&] {
            const std::set<std::string> have = ShroomPlants();
            for (const std::string& k : want)
                if (!have.count(k)) return false;
            return true;
        }))
        return;
    Check(true, "5: every mushroom plant the host's spore hit made stands on the client (" + hostPlants + ")");
    Mark("host_plants_seen");

    // 6. This peer's own spore hit plants nothing here: its body is refused (the cause) and no plant stands when the
    // synchronous call returns.
    if (!Await("client_throw_go")) return;
    const std::set<std::string> before = ShroomPlants();
    const uint64_t was = RefusalNow(kSporeTag);
    const bool hitRan = SporeHit();
    const uint64_t refused = RefusalNow(kSporeTag) - was;
    const std::set<std::string> after = NewPlants(before);
    if (refused == 0) {
        if (!hitRan) Invalid("6: the client's spore hit did not dispatch (no plantable ground, component or material) and the gate counted none");
        else Check(false, "6: the client's own spore hit was not refused here (refused +0, plants made: " + Join(after) + ")");
        return;
    }
    if (!Check(after.empty(), "6: the client's own spore hit was refused " + std::to_string(refused) +
                                  " time(s) and planted nothing here (" + Join(after) + ")"))
        return;
    Mark("client_threw");
    if (!Await("host_done")) return;
    Mark("client_done");
    UE_LOGI("mushroom: the client's %d checks held", g_held);
}

}  // namespace

DWORD WINAPI MushroomThread(LPVOID /*arg*/) {
    if (!PS::Begin("mushroom")) return 0;
    if (IsClientRole()) RunClient();
    else                RunHost();
    return 0;
}

}  // namespace harness::autotest
