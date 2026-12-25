// coop/dev/opening_drill_world.cpp -- what the opening drill puts into the world and what it reads there.

#include "opening_drill_detail.h"

#include "coop/element/registry.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/actors/spawner_stamp.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/order_economy.h"
#include "ue_wrap/world/world_singleton.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace coop::dev::opening_drill::detail {

namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace OI = ue_wrap::object_index;

constexpr wchar_t kBoxClass[] = L"prop_orderBox_C";
constexpr wchar_t kBurgerClass[] = L"prop_burger_C";
constexpr wchar_t kPlainItem[] = L"prop_C";          // spawned by its row name
constexpr wchar_t kOwnItem[] = L"prop_ducttape_C";   // spawned by its class
constexpr wchar_t kFoodItem[] = L"prop_food_C";      // what a burger unwraps into
constexpr float kNearCm = 300.f;                     // the births round a box or burger that are its own
constexpr float kRadToDeg = 57.2957795f;

void Collect(void* ctx, void* obj, int32_t) {
    if (!R::IsDefaultObject(obj)) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
}

void* ClassOfName(const wchar_t* name) {
    namespace CR = ue_wrap::class_resolve;
    if (void* const c = OI::ClassByName(name)) return c;
    const CR::Resolved r = CR::ResolveClass(name, CR::AnyFamily(), CR::Load::Immediate);
    return r.state == CR::ClassState::Found ? r.cls : nullptr;
}

// Spawn `cls` as the host's own; `beforeFinish` writes the deferred actor's fields, false refusing the spawn.
void* Spawn(const wchar_t* className, const ue_wrap::FVector& at, bool (*beforeFinish)(void*, void*)) {
    void* const cls = ClassOfName(className);
    const ue_wrap::FRotator rot{0.f, 0.f, 0.f};
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, rot) : nullptr;
    if (!a) return nullptr;
    ue_wrap::spawner_stamp::Stamp(cls, a);
    const bool written = !beforeFinish || beforeFinish(a, cls);
    if (!E::FinishDeferredSpawn(a, at, rot)) return nullptr;
    if (written) return a;
    E::DestroyActor(a);
    return nullptr;
}

bool WriteOrder(void* box, void* cls) {
    const int32_t off = R::FindPropertyOffset(cls, L"order");
    if (off < 0 || !ClassOfName(kPlainItem) || !ClassOfName(kOwnItem)) return false;
    ue_wrap::order_economy::QueuedOrder order;
    // {store row, class, prop row}: no store row, so each item is built from its class, the prop_C with its row name.
    order.items = {{L"", kPlainItem, L"cup"}, {L"", kOwnItem, L""}};
    order.eta = 0.f;
    return ue_wrap::order_economy::WriteOrderInto(static_cast<uint8_t*>(box) + off, order);
}

bool StandingBox(void* box, void* cls) {
    ue_wrap::prop::WriteFrozen(box, true);
    return WriteOrder(box, cls);
}

// saveSlot's three parallel arrays: the advancement's name, whether it is completed, its row with the progress.
struct ScriptArray { uint8_t* data; int32_t num, max; };

bool Grab(E::MainPlayerGrabState& out) { return E::ReadMainPlayerGrabState(Me(), out); }

}  // namespace

void* Me() { return coop::players::Registry::Get().Local(); }

bool Live(void* actor) { return actor && R::IsLive(actor); }

uint32_t EidOf(void* actor) {
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

void* SpawnOrderBox(const ue_wrap::FVector& at, bool standing) {
    return Spawn(kBoxClass, at, standing ? &StandingBox : &WriteOrder);
}

void* SpawnBurger(const ue_wrap::FVector& at) { return Spawn(kBurgerClass, at, nullptr); }

void* SpawnTape(const ue_wrap::FVector& at) { return Spawn(kOwnItem, at, nullptr); }

ue_wrap::FVector Beside(const ue_wrap::FVector& from, const ue_wrap::FVector& dir, float ahead) {
    return ue_wrap::FVector{from.X + dir.X * ahead, from.Y + dir.Y * ahead, from.Z};
}

bool GroundSpot(const ue_wrap::FVector& from, const ue_wrap::FVector& dir, float height, ue_wrap::FVector& out) {
    const float feet = from.Z - E::GetActorCharacterHalfHeight(Me());
    for (int i = 0; i < 8; ++i) {
        const float a = static_cast<float>(i) * 0.7853982f, c = std::cos(a), s = std::sin(a);
        const ue_wrap::FVector at = Beside(from, {dir.X * c - dir.Y * s, dir.X * s + dir.Y * c, 0.f}, kAheadCm);
        ue_wrap::trace::Hit ground;
        if (!ue_wrap::trace::LineHitStatDyn(Me(), {at.X, at.Y, at.Z + 50.f}, {at.X, at.Y, at.Z - 250.f}, &ground) ||
            !ground.blocked)
            continue;
        const float up = ground.point.Z - feet;
        if (up < -4.f || up > 25.f) continue;
        out = {at.X, at.Y, ground.point.Z + height * 0.5f + 2.f};
        return true;
    }
    return false;
}

bool SeenSpot(const ue_wrap::FVector& from, const ue_wrap::FVector& dir, ue_wrap::FVector& out) {
    constexpr float kEyeUpCm = 60.f, kPast = 1.3f;   // the eye over the pawn's middle, and room behind the burger
    const ue_wrap::FVector eye{from.X, from.Y, from.Z + kEyeUpCm};
    for (int i = 0; i < 8; ++i) {
        const float a = static_cast<float>(i) * 0.7853982f, c = std::cos(a), s = std::sin(a);
        const ue_wrap::FVector at = Beside(from, {dir.X * c - dir.Y * s, dir.X * s + dir.Y * c, 0.f}, kAheadCm);
        const ue_wrap::FVector past{eye.X + (at.X - eye.X) * kPast, eye.Y + (at.Y - eye.Y) * kPast,
                                    eye.Z + (at.Z - eye.Z) * kPast};
        ue_wrap::trace::Hit hit;
        if (!ue_wrap::trace::SphereHitChannel(Me(), eye, past, 15.f, 0, nullptr, 0, &hit) || hit.blocked) continue;
        out = at;
        return true;
    }
    return false;
}

void SayLook(void* target) {
    void* const look = E::ReadMainPlayerLookAtActor(Me());
    E::MainPlayerGrabState grab{};
    Grab(grab);
    ue_wrap::FVector at{};
    E::TryGetActorLocation(target, at);
    const ue_wrap::FVector eye = E::GetCameraLocation();
    ue_wrap::trace::Hit hit;
    const bool read = ue_wrap::trace::SphereHitChannel(
        Me(), eye, {eye.X + (at.X - eye.X) * 1.3f, eye.Y + (at.Y - eye.Y) * 1.3f, eye.Z + (at.Z - eye.Z) * 1.3f}, 2.f, 0,
        nullptr, 0, &hit);
    void* const level = UseLineHit();
    Fact("look: at '%ls' (the target: %d), off=%.0f, the level line meets '%ls' (the target: %d)",
         Live(look) ? R::ClassNameOf(look).c_str() : L"nothing", look == target ? 1 : 0, OffDeg(target),
         Live(level) ? R::ClassNameOf(level).c_str() : L"nothing", level == target ? 1 : 0);
    Fact("look: at '%ls', grabbing=%d, a line from the eye to the target meets '%ls' (read=%d, %.0f cm)",
         Live(look) ? R::ClassNameOf(look).c_str() : L"nothing", grab.grabbingActor ? 1 : 0,
         hit.blocked && hit.actor ? R::ClassNameOf(hit.actor).c_str() : L"nothing", read ? 1 : 0, hit.distance);
}

void* UseLineHit() {
    ue_wrap::FVector me{};
    if (!E::TryGetActorLocation(Me(), me)) return nullptr;
    const ue_wrap::FVector f = E::GetActorForwardVector(Me());
    ue_wrap::trace::Hit hit;
    const bool read = ue_wrap::trace::LineHitChannel(
        Me(), me, {me.X + f.X * 150.f, me.Y + f.Y * 150.f, me.Z + f.Z * 150.f}, 0, nullptr, 0, &hit);
    return read && hit.blocked ? hit.actor : nullptr;
}

bool IsBox(void* actor) { return Live(actor) && R::ClassOf(actor) == OI::ClassByName(kBoxClass); }

float BoxHeight(void* box) {
    ue_wrap::FVector origin{}, extent{};
    return Live(box) && E::GetActorBounds(box, true, origin, extent) ? extent.Z * 2.f : 0.f;
}

ue_wrap::FVector FlatDir(const ue_wrap::FVector& from, const ue_wrap::FVector& to) {
    const float x = to.X - from.X, y = to.Y - from.Y;
    const float len = std::sqrt(x * x + y * y);
    return len > 1.f ? ue_wrap::FVector{x / len, y / len, 0.f} : ue_wrap::FVector{1.f, 0.f, 0.f};
}

void Items(std::vector<void*>& out) {
    out.clear();
    OI::DrainAll();
    for (const wchar_t* name : {kPlainItem, kOwnItem, kFoodItem})
        if (void* const cls = OI::ClassByName(name)) OI::ForEachInstance(cls, &Collect, &out);
    std::sort(out.begin(), out.end());
}

void BornNear(const std::vector<void*>& before, const ue_wrap::FVector* near_, std::vector<void*>& out) {
    std::vector<void*> now, born;
    Items(now);
    std::set_difference(now.begin(), now.end(), before.begin(), before.end(), std::back_inserter(born));
    out.clear();
    for (void* const a : born) {
        ue_wrap::FVector at{};
        if (!Live(a) || !E::TryGetActorLocation(a, at)) continue;
        if (near_) {
            const float x = at.X - near_->X, y = at.Y - near_->Y, z = at.Z - near_->Z;
            if (x * x + y * y + z * z > kNearCm * kNearCm) continue;
        }
        out.push_back(a);
    }
}

void Destroy(const std::vector<ue_wrap::CachedObjRef>& refs) {
    for (const ue_wrap::CachedObjRef& r : refs)
        if (void* const a = r.Get()) E::DestroyActor(a);
}

bool SetAlt(bool on) {
    void* const me = Me();
    int32_t off = -1;
    uint8_t mask = 0;
    if (!Live(me) || !R::FindBoolProperty(R::ClassOf(me), L"input_alt", off, mask)) return false;
    uint8_t* const b = static_cast<uint8_t*>(me) + off;
    *b = on ? static_cast<uint8_t>(*b | mask) : static_cast<uint8_t>(*b & ~mask);
    return true;
}

void Face(void* target) {
    ue_wrap::FVector me{}, at{};
    if (!Live(target) || !E::TryGetActorLocation(Me(), me) || !E::TryGetActorLocation(target, at)) return;
    const ue_wrap::FRotator r{0.f, std::atan2(at.Y - me.Y, at.X - me.X) * kRadToDeg, 0.f};
    E::SetControlRotation(E::GetController(Me()), r);
}

float OffDeg(void* target) {
    ue_wrap::FVector me{}, at{};
    if (!Live(target) || !E::TryGetActorLocation(Me(), me) || !E::TryGetActorLocation(target, at)) return 180.f;
    const ue_wrap::FVector to = FlatDir(me, at);
    const ue_wrap::FVector f = E::GetActorForwardVector(Me());
    const float len = std::sqrt(f.X * f.X + f.Y * f.Y);
    if (len < 0.001f) return 180.f;
    return std::acos(std::clamp((f.X * to.X + f.Y * to.Y) / len, -1.f, 1.f)) * kRadToDeg;
}

int PullsHeavy() {
    void* const me = Me();
    int32_t off = -1;
    uint8_t mask = 0;
    if (!Live(me) || !R::FindBoolProperty(R::ClassOf(me), L"grabsHeavy", off, mask)) return -1;
    return (*(static_cast<const uint8_t*>(me) + off) & mask) ? 1 : 0;
}

bool Holds(void* actor) {
    E::MainPlayerGrabState grab{};
    return actor && Grab(grab) && (grab.grabbingActor == actor || grab.holdingActor == actor);
}

bool HandEmpty() {
    E::MainPlayerGrabState grab{};
    return Grab(grab) && !grab.grabbingActor && !grab.holdingActor;
}

void LetGo() {
    E::MainPlayerGrabState grab{};
    if (!Grab(grab) || !Live(grab.grabbingActor)) return;
    const int before = PullsHeavy();
    const bool gone = E::ReleaseMainPlayerGrabIfHolding(Me(), grab.grabbingActor);
    const int after = PullsHeavy();
    Fact("let go: ran=%d heavy before=%d after=%d", gone ? 1 : 0, before, after);
    // Left on, the pawn's tick walks its player by itself.
    if (after == 1) Failed(Fail::StillPulled);
}

bool ReadAdvancement(Advancement& out) {
    out = Advancement{};
    void* const slot = ue_wrap::inventory::ResolveSaveSlot();
    void* const cls = slot ? R::ClassOf(slot) : nullptr;
    if (!cls) return false;
    const int32_t names = R::FindPropertyOffset(cls, L"advancementsNames");
    const int32_t done = R::FindPropertyOffset(cls, L"advancementsCompleted");
    const int32_t rows = R::FindPropertyOffset(cls, L"advancements");
    void* const st = R::PropertyArrayInnerStruct(cls, L"advancements");
    const int32_t stride = R::StructSize(st);
    const int32_t progress = st ? R::FindPropertyOffsetByPrefix(st, L"progress_") : -1;
    const int32_t target = st ? R::FindPropertyOffsetByPrefix(st, L"progressTarget_") : -1;
    if (names < 0 || done < 0 || rows < 0 || stride <= 0 || progress < 0 || target < 0) return false;
    const uint8_t* const base = static_cast<const uint8_t*>(slot);
    const auto& n = *reinterpret_cast<const ScriptArray*>(base + names);
    const auto& d = *reinterpret_cast<const ScriptArray*>(base + done);
    const auto& r = *reinterpret_cast<const ScriptArray*>(base + rows);
    for (int32_t i = 0; i < n.num; ++i) {
        if (!R::NameEquals(reinterpret_cast<const R::FName*>(n.data)[i], L"burger")) continue;
        if (i >= d.num || i >= r.num) return false;
        out.present = true;
        out.completed = d.data[i] != 0;
        out.progress = *reinterpret_cast<const int32_t*>(r.data + i * stride + progress);
        out.target = *reinterpret_cast<const int32_t*>(r.data + i * stride + target);
        break;
    }
    return true;
}

bool StoryMode() {
    void* const gi = ue_wrap::world_singleton::GameInstance();
    const int32_t off = gi ? R::FindPropertyOffset(R::ClassOf(gi), L"gamemode") : -1;
    return off >= 0 && *(static_cast<const uint8_t*>(gi) + off) == 0;
}

}  // namespace coop::dev::opening_drill::detail
