// coop/dev/births_drill_world.cpp -- what both halves of the creature births drill read and do in their own world. See
// coop/dev/births_drill.h.

#include "births_drill_internal.h"  // what the halves share (src-local)

#include "coop/creatures/npc_sync.h"  // NpcFamily
#include "coop/element/registry.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/world/world_actor_sync.h"  // WorldActorFamily
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/world/daynightcycle.h"
#include "ue_wrap/world/world_singleton.h"

#include <algorithm>
#include <cmath>
#include <cwchar>

namespace coop::dev::births_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace CR = ue_wrap::class_resolve;
namespace OI = ue_wrap::object_index;
using ue_wrap::FVector;

const wchar_t* const kNames[] = {
    L"kerfurOmega_C", L"npc_arirFollower_C", L"deer_C", L"npc_krampus_C", L"npc_goreSlither_C", L"antibreather_C",
    L"npc_ariral_pigBeater_C", L"npc_ariral_shooter_C", L"fossilhound_C", L"arirSlapper_C", L"npc_zombie_C",
    L"fireball_C", L"wendussy_C", L"fire_C", L"prop_tv2_floor_C", L"prop_tv2_floor1_C",
};
static_assert(sizeof(kNames) / sizeof(kNames[0]) == static_cast<size_t>(Kind::Count));

uint32_t g_made[static_cast<size_t>(Kind::Count)];  // mirrors made here, game thread

std::vector<std::pair<void*, int32_t>> InstancesOf(const wchar_t* className) {
    std::vector<std::pair<void*, int32_t>> out;
    OI::DrainAll();
    if (void* const cls = OI::ClassByName(className))
        OI::ForEachInstance(cls, [](void* ctx, void* obj, int32_t index) {
            if (!obj || !R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
            static_cast<std::vector<std::pair<void*, int32_t>>*>(ctx)->emplace_back(obj, index);
        }, &out);
    return out;
}

bool CallWith(void* object, ue_wrap::ParamFrame& frame) {
    return object && frame.valid() && ue_wrap::Call(object, frame);
}
ue_wrap::ParamFrame FrameFor(void* object, const wchar_t* verb) {
    return ue_wrap::ParamFrame(object ? R::FindDispatchFunctionCached(R::ClassOf(object), verb) : nullptr);
}

}  // namespace

const wchar_t* ClassName(Kind kind) { return kNames[static_cast<size_t>(kind)]; }

bool Load(Kind kind) {
    if (kind >= Kind::TvFloor) return CR::ResolveClass(ClassName(kind), CR::AnyFamily(), CR::Load::Immediate).cls != nullptr;
    const CR::Family& family =
        kind < Kind::Fireball ? coop::npc_sync::NpcFamily() : coop::world_actor_sync::WorldActorFamily();
    return CR::ResolveClass(ClassName(kind), family, CR::Load::Immediate).cls != nullptr;
}

void NoteMade(const wchar_t* className) {
    for (size_t i = 0; i < static_cast<size_t>(Kind::Count); ++i)
        if (std::wcscmp(className, kNames[i]) == 0) ++g_made[i];
}

uint32_t Made(Kind kind) { return g_made[static_cast<size_t>(kind)]; }

Seen Live(Kind kind) { return Seen{InstancesOf(ClassName(kind))}; }

std::vector<void*> NewSince(Kind kind, const Seen& before) {
    std::vector<void*> out;
    for (const auto& now : InstancesOf(ClassName(kind)))
        if (std::find(before.live.begin(), before.live.end(), now) == before.live.end()) out.push_back(now.first);
    return out;
}

uint32_t Alive(Kind kind) { return static_cast<uint32_t>(InstancesOf(ClassName(kind)).size()); }

bool HasElement(void* actor) {
    return coop::element::Registry::Get().EidForActor(actor) != coop::element::kInvalidId;
}

uint32_t Bound(Kind kind) {
    uint32_t n = 0;
    for (const auto& one : InstancesOf(ClassName(kind)))
        if (HasElement(one.first)) ++n;
    return n;
}

void* Me() { return coop::players::Registry::Get().Local(); }

bool At(void* actor, FVector& out) { return actor && E::TryGetActorLocation(actor, out); }

bool Beside(const FVector& from, float dist, float degrees, FVector& out) {
    const float rad = degrees * 3.14159265f / 180.f;
    out = from;
    out.X += std::cos(rad) * dist;
    out.Y += std::sin(rad) * dist;
    FVector onNav{};
    if (!E::ProjectToNav(Me(), out, FVector{1500.f, 1500.f, 20000.f}, &onNav)) return false;
    out = onNav;
    out.Z += 100.f;
    return true;
}

bool Near(float dist, float degrees, FVector& out) {
    FVector me{};
    if (!At(Me(), me)) return false;
    for (int i = 0; i < 8; ++i)
        if (Beside(me, dist, degrees + 45.f * i, out)) return true;
    return false;
}

void* Instance(const wchar_t* className) {
    const auto all = InstancesOf(className);
    return all.empty() ? nullptr : all.front().first;
}

void* Stand(const wchar_t* className, const FVector& at) {
    void* const cls = CR::ResolveClass(className, CR::AnyFamily(), CR::Load::Immediate).cls;
    return cls ? E::SpawnActor(cls, at) : nullptr;
}

bool SpawnKrampus(void* tree) {
    ue_wrap::ParamFrame frame = FrameFor(tree, L"spawnKrampus");
    const int32_t time[3] = {0, 0, 0};  // FIntVector, not read by the body
    return frame.valid() && frame.SetRaw(L"time", time, sizeof time) && CallWith(tree, frame);
}

bool RunFollowerTrigger(void* trigger) {
    ue_wrap::ParamFrame frame = FrameFor(trigger, L"runTrigger");
    return frame.valid() && frame.Set<void*>(L"owner", nullptr) && frame.Set<int32_t>(L"index", 0) &&
           CallWith(trigger, frame);
}

bool HitEgg(void* egg, void* player) {
    ue_wrap::ParamFrame frame = FrameFor(egg, L"damageByPlayer");  // `hit` stays zeroed
    return frame.valid() && frame.Set<void*>(L"player", player) && frame.Set<float>(L"damage", 1.f) &&
           CallWith(egg, frame);
}

bool TryPigShooter(void* treehouse) {
    return ue_wrap::component_calls::CallParamlessNamed(treehouse, L"trySpawnPigShooter");
}

bool TickHound(void* ticker) {
    ue_wrap::ParamFrame frame = FrameFor(ticker, L"ReceiveTick");
    return frame.valid() && frame.Set<float>(L"DeltaSeconds", 0.016f) && CallWith(ticker, frame);
}

bool SpawnSlithers(void* spawner) { return ue_wrap::component_calls::CallParamlessNamed(spawner, L"spawn"); }

bool ThrowFireball(void* krampus) { return ue_wrap::component_calls::CallParamlessNamed(krampus, L"throwFireball"); }

bool BreakBottle(void* bottle) { return ue_wrap::component_calls::CallParamlessNamed(bottle, L"broken"); }

uint32_t GrayboarsNear(void* treehouse) {
    FVector at{};
    if (!At(treehouse, at)) return 0;
    uint32_t n = 0;
    for (const auto& one : InstancesOf(L"grayboar_C")) {
        FVector p{};
        if (!At(one.first, p)) continue;
        const float dx = p.X - at.X, dy = p.Y - at.Y, dz = p.Z - at.Z;
        if (dx * dx + dy * dy + dz * dz < 10000.f * 10000.f) ++n;
    }
    return n;
}

bool SlapperFree() {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    if (!gm) return false;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(gm), L"slappers");
    if (off < 0) return false;
    const int32_t slappers = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(gm) + off);
    return slappers <= 0 && InstancesOf(L"boarInvasion_C").empty();
}

bool IsNight() {
    int32_t hour = 0, minute = 0, day = 0;
    if (!ue_wrap::daynightcycle::ReadTimeZ(hour, minute, day)) return false;
    return day >= 8 && (hour >= 20 || hour <= 6);
}

bool StandThief(const FVector& other) {
    FVector me{};
    if (!At(Me(), me)) return false;
    float dx = me.X - other.X, dy = me.Y - other.Y;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1.f) return false;
    dx /= len;
    dy /= len;
    void* const pillow = Stand(L"prop_ariralPillow_C", FVector{me.X + dx * 150.f, me.Y + dy * 150.f, me.Z + 80.f});
    // The summoner took its start as it began play, in the spawn; the owner now goes past its 100 m.
    return pillow && E::SetActorLocation(pillow, FVector{me.X + dx * 11000.f, me.Y + dy * 11000.f, me.Z + 300.f});
}

uint64_t HintRefusals() {
    const coop::hint_feed::Totals totals = coop::hint_feed::Read();
    const auto& tally = totals.byKind[static_cast<size_t>(coop::hint_feed::Kind::Refusal)];
    return tally.popup + tally.chat + tally.hidden + tally.silenced;
}

}  // namespace coop::dev::births_drill::detail
