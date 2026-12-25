// coop/dev/used_box_probe_world.cpp -- what the used box probe puts into the world and what it reads there.

#include "used_box_probe_detail.h"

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
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/order_economy.h"
#include "ue_wrap/world/world_singleton.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace coop::dev::used_box_probe::detail {

namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace OI = ue_wrap::object_index;

constexpr wchar_t kBoxClass[] = L"prop_orderBox_C";
constexpr wchar_t kPlainItem[] = L"prop_C";          // spawned by its row name
constexpr wchar_t kOwnItem[] = L"prop_ducttape_C";   // spawned by its class
constexpr float kNearCm = 300.f;                     // the births round a box that are its own
constexpr float kRadToDeg = 57.2957795f;

void Collect(void* ctx, void* obj, int32_t) {
    if (!R::IsDefaultObject(obj)) static_cast<std::vector<void*>*>(ctx)->push_back(obj);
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

bool RugFields(void* rug, void* cls) {
    const int32_t type = R::FindPropertyOffset(cls, L"type");
    const int32_t name = R::FindPropertyOffset(cls, L"name");
    if (type < 0 || name < 0) return false;
    *reinterpret_cast<int32_t*>(static_cast<uint8_t*>(rug) + type) = 0;
    *reinterpret_cast<R::FName*>(static_cast<uint8_t*>(rug) + name) = ue_wrap::fname_utils::StringToFName(L"rug_0");
    return true;
}

// saveSlot's three parallel arrays: the advancement's name, whether it is completed, its row with the progress.
struct ScriptArray { uint8_t* data; int32_t num, max; };

struct Advancement {
    bool present = false, completed = false;
    int32_t progress = 0, target = 0;
};

bool ReadAdvancement(Advancement& out) {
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

// The game instance's mode byte: progressAdvancement does nothing outside the story mode (0).
int GameMode() {
    void* const gi = ue_wrap::world_singleton::GameInstance();
    const int32_t off = gi ? R::FindPropertyOffset(R::ClassOf(gi), L"gamemode") : -1;
    return off >= 0 ? *(static_cast<const uint8_t*>(gi) + off) : -1;
}

}  // namespace

void* Me() { return coop::players::Registry::Get().Local(); }

bool Live(void* actor) { return actor && R::IsLive(actor); }

void* ClassOfName(const wchar_t* name) {
    namespace CR = ue_wrap::class_resolve;
    if (void* const c = OI::ClassByName(name)) return c;
    const CR::Resolved r = CR::ResolveClass(name, CR::AnyFamily(), CR::Load::Immediate);
    return r.state == CR::ClassState::Found ? r.cls : nullptr;
}

uint32_t EidOf(void* actor) {
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(actor);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}

void* Spawn(const wchar_t* className, const ue_wrap::FVector& at, float yawDeg, bool (*beforeFinish)(void*, void*)) {
    void* const cls = ClassOfName(className);
    const ue_wrap::FRotator rot{0.f, yawDeg, 0.f};
    void* const a = cls ? E::BeginDeferredSpawn(cls, at, rot) : nullptr;
    if (!a) return nullptr;
    ue_wrap::spawner_stamp::Stamp(cls, a);
    const bool written = !beforeFinish || beforeFinish(a, cls);
    if (!E::FinishDeferredSpawn(a, at, rot)) return nullptr;
    if (written) return a;
    E::DestroyActor(a);
    return nullptr;
}

void* SpawnOrderBox(const ue_wrap::FVector& at, bool standing) {
    return Spawn(kBoxClass, at, 0.f, standing ? &StandingBox : &WriteOrder);
}

void* SpawnRug(const ue_wrap::FVector& at, float yawDeg) { return Spawn(L"rug_C", at, yawDeg, &RugFields); }

ue_wrap::FVector Beside(const ue_wrap::FVector& from, const ue_wrap::FVector& dir, float ahead, bool floor) {
    const float down = floor ? E::GetActorCharacterHalfHeight(Me()) - 15.f : 0.f;
    return ue_wrap::FVector{from.X + dir.X * ahead, from.Y + dir.Y * ahead, from.Z - down};
}

ue_wrap::FVector FlatDir(const ue_wrap::FVector& from, const ue_wrap::FVector& to) {
    const float x = to.X - from.X, y = to.Y - from.Y;
    const float len = std::sqrt(x * x + y * y);
    return len > 1.f ? ue_wrap::FVector{x / len, y / len, 0.f} : ue_wrap::FVector{1.f, 0.f, 0.f};
}

void Actors(std::vector<void*>& out) {
    out.clear();
    OI::DrainAll();
    OI::ForEachInstanceOfKind(R::FindClass(L"Actor"), &Collect, &out);
    std::sort(out.begin(), out.end());
}

void BornSince(const std::vector<void*>& before, std::vector<void*>& out) {
    std::vector<void*> now;
    Actors(now);
    out.clear();
    std::set_difference(now.begin(), now.end(), before.begin(), before.end(), std::back_inserter(out));
}

void Items(std::vector<void*>& out) {
    out.clear();
    OI::DrainAll();
    for (const wchar_t* name : {kPlainItem, kOwnItem})
        if (void* const cls = OI::ClassByName(name)) OI::ForEachInstance(cls, &Collect, &out);
    std::sort(out.begin(), out.end());
}

size_t ItemsSince(const std::vector<void*>& before, const ue_wrap::FVector& near_, bool destroy) {
    std::vector<void*> now, born;
    Items(now);
    std::set_difference(now.begin(), now.end(), before.begin(), before.end(), std::back_inserter(born));
    size_t n = 0;
    for (void* const a : born) {
        ue_wrap::FVector at{};
        if (!Live(a) || !E::TryGetActorLocation(a, at)) continue;
        const float x = at.X - near_.X, y = at.Y - near_.Y, z = at.Z - near_.Z;
        if (x * x + y * y + z * z > kNearCm * kNearCm) continue;
        ++n;
        if (destroy) E::DestroyActor(a);
    }
    return n;
}

int CountRugs() {
    OI::DrainAll();
    std::vector<void*> rugs;
    if (void* const cls = OI::ClassByName(L"rug_C")) OI::ForEachInstance(cls, &Collect, &rugs);
    return static_cast<int>(rugs.size());
}

void LogActor(const char* what, size_t i, void* actor, uint32_t eid) {
    const bool live = Live(actor);
    Fact("%s i=%zu class=%ls name=%ls eid=%u", what, i, live ? R::ClassNameOf(actor).c_str() : L"-",
         live ? ue_wrap::prop::GetPropNameString(actor).c_str() : L"-", eid);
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
    if (!Live(target) || !E::TryGetActorLocation(Me(), me) || !E::TryGetActorLocation(target, at)) return -1.f;
    const ue_wrap::FVector to = FlatDir(me, at);
    const ue_wrap::FVector f = E::GetActorForwardVector(Me());
    const float len = std::sqrt(f.X * f.X + f.Y * f.Y);
    if (len < 0.001f) return -1.f;
    return std::acos(std::clamp((f.X * to.X + f.Y * to.Y) / len, -1.f, 1.f)) * kRadToDeg;
}

void LogAdvancement(const char* peer, const char* when) {
    Advancement a;
    if (!ReadAdvancement(a)) return Missed(Miss::AdvanceRead);
    Fact("burger advancement peer=%s when=%s mode=%d present=%d completed=%d progress=%d target=%d", peer, when, GameMode(),
         a.present ? 1 : 0, a.completed ? 1 : 0, a.progress, a.target);
}

}  // namespace coop::dev::used_box_probe::detail
