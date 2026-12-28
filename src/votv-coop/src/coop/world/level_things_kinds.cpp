// coop/world/level_things_kinds.cpp -- see level_things_kinds.h.

#include "level_things_kinds.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>
#include <cstring>
#include <iterator>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::level_things::kinds {
namespace {

namespace CC = ue_wrap::component_calls;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace WI = ue_wrap::world_instances;
using ue_wrap::FRotator;
using ue_wrap::FVector;

// The dish's graph: the entry that opens the base and the one that closes it. Each ends the graph on its own.
constexpr int32_t kEntryDishOpen = 10, kEntryDishClose = 918;
std::unordered_map<uint64_t, uint32_t> g_nameIds;   // an engine name is one id for the process

bool Flag(R::BoolOffset& prop, void* thing, bool& out) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!prop.Of(thing, off, mask) || off < 0) return false;
    out = (static_cast<const uint8_t*>(thing)[off] & mask) != 0;
    return true;
}

bool FlagAs(R::BoolOffset& prop, void* thing, uint32_t& on) {
    bool is = false;
    if (!Flag(prop, thing, is)) return false;
    on = is ? 1u : 0u;
    return true;
}

}  // namespace

R::BoolOffset g_vis{L"vis"}, g_isVis{L"isVis"}, g_seen{L"seen"};

void* Ref(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

constexpr uint32_t kHashSeed = 2166136261u, kHashStep = 16777619u;   // FNV-1a
uint32_t Fold(uint32_t h) { return (h ^ (h >> 24)) & 0xFFFFFFu; }     // a float holds 24 bits whole

// A thing the save makes again is named by each machine as it is born, and copies of one kind share a save key: a candle, a
// rack or a warp box is told by the place it never leaves, in tenths of a metre.
bool ByPlace(void* thing) {
    for (const Kind k : {Kind::Candle, Kind::Rack, Kind::Warp})
        if (R::NameEquals(R::NameOf(R::ClassOf(thing)), kStates[static_cast<size_t>(k)].cls)) return true;
    return false;
}

// A picture is born in play, under a name of each machine's own, and there is one.
uint32_t IdOf(void* thing) {
    if (R::NameEquals(R::NameOf(R::ClassOf(thing)), kPicture)) return 1;
    if (ByPlace(thing)) {
        FVector at{};
        if (!E::TryGetActorLocation(thing, at)) return 0;
        uint32_t h = kHashSeed;
        for (const float v : {at.X, at.Y, at.Z}) h = (h ^ static_cast<uint32_t>(std::lround(v / 10.f))) * kHashStep;
        return Fold(h);
    }
    const R::FName& n = R::NameOf(thing);
    const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(n.ComparisonIndex)) << 32) | static_cast<uint32_t>(n.Number);
    const auto it = g_nameIds.find(key);
    if (it != g_nameIds.end()) return it->second;
    uint32_t h = kHashSeed;   // the letters in lower case: a name keeps the spelling it was first asked in
    for (const wchar_t c : R::ToString(n)) {
        const wchar_t low = c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + 32) : c;
        h = (h ^ static_cast<uint32_t>(low)) * kHashStep;
    }
    h = Fold(h);
    g_nameIds.emplace(key, h);
    return h;
}

bool Is(R::BoolOffset& prop, void* thing) {
    bool on = false;
    return Flag(prop, thing, on) && on;
}
void PutFlag(R::BoolOffset& prop, void* thing, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!prop.Of(thing, off, mask) || off < 0) return;
    uint8_t& b = static_cast<uint8_t*>(thing)[off];
    b = static_cast<uint8_t>(on ? b | mask : b & ~mask);
}
namespace {

// ---- the kinds that keep a state ----

R::BoolOffset g_isOn{L"isOn"}, g_hidden{L"bHidden"};

bool ReadDish(void* dish, uint32_t& on) {
    on = Ref(dish, L"r") != nullptr;
    return true;
}
bool PutDish(void* dish, uint32_t on) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(dish), L"ExecuteUbergraph_dish_Child"));
    if (!f.valid() || !f.Set<int32_t>(L"EntryPoint", on ? kEntryDishOpen : kEntryDishClose)) return false;
    return ue_wrap::Call(dish, f);
}

bool ReadLamp(void* lamp, uint32_t& on) { return FlagAs(g_isOn, lamp, on); }
bool PutLamp(void* lamp, uint32_t on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!g_isOn.Of(lamp, off, mask) || off < 0) return false;
    uint8_t& b = static_cast<uint8_t*>(lamp)[off];
    b = static_cast<uint8_t>(on ? b | mask : b & ~mask);
    return CC::CallParamlessNamed(lamp, L"upd");   // its light, its beam and its glass
}

bool ReadPrint(void* print, uint32_t& on) {
    bool hidden = false;
    if (!Flag(g_hidden, print, hidden)) return false;
    on = !hidden;
    return true;
}
bool PutPrint(void* print, uint32_t on) { return E::SetActorHiddenInGame(print, on == 0); }

// The picture: `vis` rolled, `isVis` shown, `seen` looked at since; `gen` paints it with the string its own tick gives.
constexpr const wchar_t* kGenWord = L"V2BhDu#UM&&@wP%zLcgzjkAKP9$P!$f";
bool ReadPicture(void* pic, uint32_t& on) { return FlagAs(g_isVis, pic, on); }
bool PutPicture(void* pic, uint32_t on) {
    PutFlag(g_vis, pic, on != 0);
    PutFlag(g_isVis, pic, on != 0);
    PutFlag(g_seen, pic, false);
    if (on) {
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(pic), L"gen"));
        std::wstring word(kGenWord);
        struct { const wchar_t* data; int32_t num, max; } str{word.c_str(), static_cast<int32_t>(word.size()) + 1,
                                                             static_cast<int32_t>(word.size()) + 1};
        if (!f.valid() || !f.SetRaw(L"A1", &str, sizeof(str)) || !ue_wrap::Call(pic, f)) return false;
    }
    void* const body = Ref(pic, L"body");
    return body && E::SetComponentVisible(body, on != 0, false);
}

// A rock candle's flame, both its parts hidden until it is lit. No body of the game puts it out.
bool ReadCandle(void* candle, uint32_t& on) {
    void* const flame = Ref(candle, L"flame");
    bool lit = false;
    if (!flame || !E::ReadComponentVisible(flame, lit)) return false;
    on = lit ? 1u : 0u;
    return true;
}
bool PutCandle(void* candle, uint32_t on) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(Ref(candle, L"flame")), L"SetVisibility"));
    return f.valid() && f.Set<bool>(L"bNewVisibility", on != 0) && f.Set<bool>(L"bPropagateToChildren", true) &&
           ue_wrap::Call(Ref(candle, L"flame"), f);
}

// A wine rack's bottles; `upd` picks the mesh by them.
constexpr uint32_t kMaxBottles = 1000;
int32_t* Amount(void* rack) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(rack), L"amount");
    return off >= 0 ? reinterpret_cast<int32_t*>(static_cast<uint8_t*>(rack) + off) : nullptr;
}
bool ReadRack(void* rack, uint32_t& on) {
    const int32_t* const n = Amount(rack);
    if (!n || *n < 0 || *n > static_cast<int32_t>(kMaxBottles)) return false;
    on = static_cast<uint32_t>(*n);
    return true;
}
bool PutRack(void* rack, uint32_t on) {
    int32_t* const n = Amount(rack);
    if (!n || on > kMaxBottles) return false;
    *n = static_cast<int32_t>(on);
    return CC::CallParamlessNamed(rack, L"upd");
}

// A warp box's nine tiles, a bit each, and above them whether its gate is open; `open` turns the gate with its sound.
constexpr int32_t kTiles = 9;
R::BoolOffset g_opened{L"opened"};
struct BoolArray {
    uint8_t* data;
    int32_t num, max;
};
BoolArray* Tiles(void* box) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(box), L"tiles");
    auto* const a = off >= 0 ? reinterpret_cast<BoolArray*>(static_cast<uint8_t*>(box) + off) : nullptr;
    return a && a->data && a->num == kTiles ? a : nullptr;
}
bool ReadWarp(void* box, uint32_t& on) {
    const BoolArray* const a = Tiles(box);
    bool opened = false;
    if (!a || !Flag(g_opened, box, opened)) return false;
    on = opened ? 1u << kTiles : 0u;
    for (int32_t i = 0; i < kTiles; ++i) on |= a->data[i] ? 1u << i : 0u;
    return true;
}
bool PutWarp(void* box, uint32_t on) {
    BoolArray* const a = Tiles(box);
    bool opened = false;
    if (!a || on >> (kTiles + 1) || !Flag(g_opened, box, opened)) return false;
    for (int32_t i = 0; i < kTiles; ++i) a->data[i] = (on >> i) & 1u;
    const bool want = (on >> kTiles) != 0;
    if (want == opened) return CC::CallParamlessNamed(box, L"upd");
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(box), L"open"));
    return f.valid() && f.Set<bool>(L"opened", want) && ue_wrap::Call(box, f) && CC::CallParamlessNamed(box, L"upd");
}

// Dice every machine throws alike.
uint32_t Mix(uint32_t h) {
    h ^= h >> 16, h *= 0x7FEB352Du, h ^= h >> 15, h *= 0x846CA68Bu;
    return h ^ (h >> 16);
}
float Dice(uint32_t seed, float most) { return (static_cast<float>(Mix(seed) & 0xFFFFu) / 32767.5f - 1.f) * most; }

constexpr float kOffsetMost = 1000.f;   // the graffiti's own roll of its pattern
constexpr float kTiltMost = 5.f;        // a plank's, degrees

struct alignas(16) Transform {
    float quat[4], at[4], scale[4];
};
static_assert(sizeof(Transform) == 48);

// Its own builder with no tilt, then each plank rolled about its length.
bool TiltFence(void* fence) {
    const int32_t range = R::FindPropertyOffset(R::ClassOf(fence), L"random_rotate");
    void* const planks = Ref(fence, L"log_1");
    if (range < 0 || !planks) return false;
    float was[2];
    const float none[2] = {0.f, 0.f};
    uint8_t* const at = static_cast<uint8_t*>(fence) + range;
    std::memcpy(was, at, sizeof(was));
    std::memcpy(at, none, sizeof(none));
    const bool built = CC::CallParamlessNamed(fence, L"gen");
    std::memcpy(at, was, sizeof(was));
    void* const cls = R::ClassOf(planks);
    ue_wrap::ParamFrame count(R::FindDispatchFunctionCached(cls, L"GetInstanceCount"));
    if (!built || !count.valid() || !ue_wrap::Call(planks, count)) return false;
    const int32_t n = count.Get<int32_t>(L"ReturnValue");
    for (int32_t i = 0; i < n; ++i) {
        ue_wrap::ParamFrame get(R::FindDispatchFunctionCached(cls, L"GetInstanceTransform"));
        Transform t{};
        if (!get.valid() || !get.Set<int32_t>(L"InstanceIndex", i) || !get.Set<bool>(L"bWorldSpace", true) || !ue_wrap::Call(planks, get) ||
            !get.GetRaw(L"OutInstanceTransform", &t, sizeof(t)))
            return false;
        const float half = Dice(IdOf(fence) + static_cast<uint32_t>(i) * 2654435761u, kTiltMost) * 0.00872664626f;
        const float s = std::sin(half), c = std::cos(half);
        const float x = t.quat[0], y = t.quat[1], z = t.quat[2], w = t.quat[3];
        t.quat[0] = x * c + w * s, t.quat[1] = y * c + z * s, t.quat[2] = z * c - y * s, t.quat[3] = w * c - x * s;
        ue_wrap::ParamFrame put(R::FindDispatchFunctionCached(cls, L"UpdateInstanceTransform"));
        if (!put.valid() || !put.Set<int32_t>(L"InstanceIndex", i) || !put.SetRaw(L"NewInstanceTransform", &t, sizeof(t)) ||
            !put.Set<bool>(L"bWorldSpace", true) || !put.Set<bool>(L"bMarkRenderStateDirty", i + 1 == n) ||
            !put.Set<bool>(L"bTeleport", true) || !ue_wrap::Call(planks, put))
            return false;
    }
    return true;
}

// The arcade's record. The game keeps one round for the machine's player, whatever cabinet it stands at; that stays its own.
bool ReadRecord(void* arcade, uint32_t& points) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(arcade), L"hscore");
    int32_t v = 0;
    if (off < 0) return false;
    std::memcpy(&v, static_cast<const uint8_t*>(arcade) + off, sizeof(v));
    points = v <= 0 ? 0u : v > 0xFFFFFF ? 0xFFFFFFu : static_cast<uint32_t>(v);
    return true;
}
bool PutRecord(void* arcade, uint32_t points) {
    uint32_t now = 0;
    if (!ReadRecord(arcade, now)) return false;
    if (now >= points) return true;   // a record of its own, asked of the host
    const int32_t v = static_cast<int32_t>(points);
    std::memcpy(static_cast<uint8_t*>(arcade) + R::FindPropertyOffset(R::ClassOf(arcade), L"hscore"), &v, sizeof(v));
    if (void* const screen = Ref(arcade, L"invWidget")) CC::CallParamlessNamed(screen, L"upd");
    return true;
}

}  // namespace

const StateRow kStates[kKinds] = {
    {kDish, "dish base", &ReadDish, &PutDish},
    {kLamp, "lamp post", &ReadLamp, &PutLamp},
    {kPrint, "footprint", &ReadPrint, &PutPrint},
    {kPicture, "picture", &ReadPicture, &PutPicture},
    {L"rockcandle_C", "rock candle", &ReadCandle, &PutCandle},
    {L"winerack_C", "wine rack", &ReadRack, &PutRack},
    {L"warpbox_C", "warp box", &ReadWarp, &PutWarp},
    {L"mg_invaders_C", "arcade record", &ReadRecord, &PutRecord},
};

bool ReadGraffiti(void* graffiti, FVector& at, FRotator& turn) {
    bool hidden = true;
    return Flag(g_hidden, graffiti, hidden) && !hidden && E::TryGetActorLocation(graffiti, at) && E::TryGetActorRotation(graffiti, turn);
}
bool RaiseBones(const FVector& at) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/misc/NewBlueprint.NewBlueprint_C");
    static R::BoolOffset s_shows{L"NewVar_0"};
    const FRotator turn{0.f, 90.f, 0.f};   // the game's own
    // Without its mark the figure ends the player's run and the game, so none is made whose mark does not read.
    int32_t off = -1;
    uint8_t mask = 0;
    if (!cls || !R::FindBoolProperty(cls, L"NewVar_0", off, mask) || off < 0) return false;
    void* const bones = E::BeginDeferredSpawn(cls, at, turn);
    if (!bones) return false;
    PutFlag(s_shows, bones, true);
    return E::FinishDeferredSpawn(bones, at, turn);
}
void InkGraffiti(void* graffiti, const FVector& at) {
    const uint32_t seed = static_cast<uint32_t>(std::lround(at.X)) * 73856093u ^ static_cast<uint32_t>(std::lround(at.Y)) * 19349663u ^
                          static_cast<uint32_t>(std::lround(at.Z)) * 83492791u;
    E::SetScalarParameterValue(Ref(graffiti, L"dynmat"), L"offset", Dice(seed, kOffsetMost));
}
void PutGraffiti(void* graffiti, const FVector& at, const FRotator& turn) {
    E::SetActorLocationAndRotation(graffiti, at, turn);
    E::SetActorHiddenInGame(graffiti, false);
    InkGraffiti(graffiti, at);
}

void SettleFences() {
    static std::vector<ue_wrap::CachedObjRef> s_done;
    void* found[32];
    const int n = WI::Find(L"splineFence_C", found, static_cast<int>(std::size(found)));
    for (int i = 0; i < n; ++i) {
        bool known = false;
        for (const ue_wrap::CachedObjRef& r : s_done) known = known || r.Is(found[i]);
        if (known || !R::IsLive(found[i])) continue;
        if (s_done.size() >= std::size(found)) s_done.clear();   // the worlds before this one
        s_done.emplace_back();
        s_done.back().Set(found[i]);
        if (!TiltFence(found[i])) UE_LOGW("level_things: a fence could not be built anew -- its planks tilt by this machine's dice");
    }
}

}  // namespace coop::level_things::kinds
