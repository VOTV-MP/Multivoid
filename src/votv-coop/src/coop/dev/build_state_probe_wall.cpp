// coop/dev/build_state_probe_wall.cpp -- the building-state probe's wall and poster acts, run by the host: an unfinished
// wall spawned the way the wallbuilder's addWall spawns it, a finished one made by the same tool's cheat path (buildWall),
// the level's own wall and poster, each read for transform and record; then a record applied to a damaged wall against
// the game's own setters. See coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "coop/building/building_enrol.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace SR = ue_wrap::save_record;
namespace OI = ue_wrap::object_index;

constexpr const wchar_t* kUnfinishedPath = L"/Game/objects/customWall_unfinished.customWall_unfinished_C";
constexpr uint32_t kSetupBoundTicks = 3000;
constexpr uint32_t kFindBoundTicks = 300;   // the object index follows the engine by a tick or more
constexpr float    kDamageShare = 0.25f;    // each damage call takes this share of the health captured
const ue_wrap::FVector  kScale{2.f, 0.2f, 1.f};    // the unfinished wall's size: the wallbuilder sizes it by scale
const ue_wrap::FRotator kRotation{0.f, 37.f, 0.f};  // and turns it, so a record's transform is not the identity

enum class Step : uint8_t { Setup, Unfinished, Built, FindBuilt, Level, Apply, End };

Step     g_step = Step::Setup;
uint32_t g_setupTick = 0;
uint32_t g_builtTick = 0;
void*    g_cls = nullptr;
ue_wrap::FVector      g_at{}, g_forward{};
ue_wrap::CachedObjRef g_unfinished, g_built;
std::vector<void*>    g_wallsBefore;

void* SpawnUnfinished(const char* label, int lane) {
    return SpawnUnfinishedWall(g_cls, Spot(g_at, g_forward, lane), label);
}

void SayUnfinished(const char* label, void* w) {
    int32_t requirement = -1, bricks = -1, shape = -1;
    ReadIntField(w, L"requirement", requirement);
    ReadIntField(w, L"bricks", bricks);
    ReadIntField(w, L"shape", shape);
    Info("%s: %s requirement=%d bricks=%d shape=%d", label, TransformOf(w).c_str(), requirement, bricks, shape);
}

void SayWall(const char* label, void* w) {
    float health = -1.f, maxHealth = -1.f;
    int32_t shape = -1;
    ReadFloatField(w, L"health", health);
    ReadFloatField(w, L"maxHealth", maxHealth);
    ReadIntField(w, L"shape", shape);
    Info("%s: %s health=%.2f maxHealth=%.2f shape=%d %s", label, TransformOf(w).c_str(), static_cast<double>(health),
         static_cast<double>(maxHealth), shape, CrackOf(w).c_str());
}

void SayRecordOf(const char* label, void* actor) {
    void* fn = FnOf(actor, L"getData");
    SR::SaveRecord rec;
    if (!fn || !SR::CaptureRecordVia(actor, fn, rec)) {
        Unmeasured("m4", "the record of %s could not be read", label);
        return;
    }
    SayRecord(label, rec);
}

void CollectWall(void* ctx, void* obj, int32_t) { static_cast<std::vector<void*>*>(ctx)->push_back(obj); }

void SnapshotWalls(std::vector<void*>& out) {
    out.clear();
    if (void* cls = OI::ClassByName(L"customWall_C")) OI::ForEachInstance(cls, &CollectWall, &out);
}

// The customWall_C that was not in the snapshot, or null.
void* NewWall() {
    std::vector<void*> now;
    SnapshotWalls(now);
    for (void* a : now) {
        bool known = false;
        for (void* b : g_wallsBefore) known = known || a == b;
        if (!known && R::IsLive(a)) return a;
    }
    return nullptr;
}

bool Persistent(void* actor) {
    void* level = R::OuterOf(actor);
    void* owner = level ? R::OuterOf(level) : nullptr;
    return owner && owner == ue_wrap::world_identity::CurrentWorld();
}

struct Level {
    void* wall = nullptr;
    void* poster = nullptr;
};

void CollectLevel(void* ctx, void* actor, void*) {
    auto* l = static_cast<Level*>(ctx);
    if (!Persistent(actor)) return;
    const std::wstring cls = R::ClassNameOf(actor);
    if (cls == L"customWall_C" && !l->wall) l->wall = actor;
    else if (cls.compare(0, 6, L"poster") == 0 && !l->poster) l->poster = actor;
}

void SayLevel() {
    Level l;
    if (!coop::building_enrol::WalkLivePieces(&CollectLevel, &l)) {
        Unmeasured("m4-level", "the live pieces could not be walked");
        return;
    }
    if (l.wall) {
        SayWall("level wall", l.wall);
        SayRecordOf("level wall", l.wall);
    } else {
        Unmeasured("m4-level", "no level wall");
    }
    if (!l.poster) {
        Unmeasured("m4-level", "no level poster");
        return;
    }
    int32_t type = -1, index = -1;
    ReadIntField(l.poster, L"type", type);
    ReadIntField(l.poster, L"index", index);
    Info("level poster: %s class=%s type=%d index=%d Custom=%d filename=%s", TransformOf(l.poster).c_str(),
         ClassOrNull(l.poster).c_str(), type, index, ReadBoolField(l.poster, L"Custom"),
         Narrow(ReadNameField(l.poster, L"filename")).c_str());
    SayRecordOf("level poster", l.poster);
}

void Reading(const char* when, void* wall) {
    float health = -1.f, maxHealth = -1.f;
    ReadFloatField(wall, L"health", health);
    ReadFloatField(wall, L"maxHealth", maxHealth);
    Event("m5-wall %s: health=%.2f maxHealth=%.2f %s", when, static_cast<double>(health), static_cast<double>(maxHealth),
          CrackOf(wall).c_str());
}

// The wall's own damage body, as addDamage reaches it.
void Damage(void* wall, float amount) {
    void* fn = FnOf(wall, L"damage");
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<float>(L"damage", amount) || !ue_wrap::Call(wall, f))
        Unmeasured("m5-wall", "damage did not run");
}

bool CallPlain(void* wall, const wchar_t* name) {
    void* fn = FnOf(wall, name);
    ue_wrap::ParamFrame f(fn);
    return fn && f.valid() && ue_wrap::Call(wall, f);
}

// A record captured from the built wall, applied after damage by loadData, by setHealth, and by writing the health field
// and running setHealthCracks (the call loadData ends with).
void ApplyWall() {
    void* wall = g_built.Get();
    void* getFn = FnOf(wall, L"getData");
    void* loadFn = FnOf(wall, L"loadData");
    SR::SaveRecord rec;
    float captured = 0.f;
    if (!wall || !getFn || !loadFn || !SR::CaptureRecordVia(wall, getFn, rec) || !ReadFloatField(wall, L"health", captured) ||
        !(captured > 0.f)) {
        Unmeasured("m5-wall", "no live built wall or its record could not be read");
        return;
    }
    Reading("captured", wall);
    Damage(wall, captured * kDamageShare);
    Reading("after damage", wall);
    if (!SR::ApplyRecordVia(wall, loadFn, rec, SR::ClassLoad::Immediate)) Unmeasured("m5-wall", "loadData did not run");
    Reading("after loadData(captured record)", wall);
    Damage(wall, captured * kDamageShare);
    Reading("after damage again", wall);
    if (!CallPlain(wall, L"setHealth")) Unmeasured("m5-wall", "setHealth did not run");
    Reading("after setHealth(), which takes no parameter", wall);
    Damage(wall, captured * kDamageShare);
    Reading("after damage a third time", wall);
    if (!WriteFloatField(wall, L"health", captured) || !CallPlain(wall, L"setHealthCracks"))
        Unmeasured("m5-wall", "the health field write or setHealthCracks did not run");
    Reading("after the captured health written and setHealthCracks()", wall);
}

}  // namespace

// The unfinished wall spawned as addWall does: a deferred spawn at the tool's transform with its scale, `shape` and
// `material` written before the finish.
void* SpawnUnfinishedWall(void* cls, const ue_wrap::FVector& loc, const char* label) {
    void* w = E::BeginDeferredSpawn(cls, loc, kRotation, 1, &kScale);
    if (!w) return nullptr;
    Label(w, label);
    WriteIntField(w, L"shape", 0);
    WriteIntField(w, L"material", -1);
    if (!E::FinishDeferredSpawn(w, loc, kRotation, &kScale)) return nullptr;
    return w;
}

Res TickWalls() {
    switch (g_step) {
    case Step::Setup:
        if (g_setupTick == 0) g_setupTick = PumpTick();
        if (!Anchor(g_at, g_forward)) {
            if (PumpTick() - g_setupTick < kSetupBoundTicks) return Res::Working;
            Unmeasured("walls", "the client's puppet was never placed");
            g_step = Step::End;
            return Res::Done;
        }
        g_cls = ue_wrap::asset_load::LoadObjectByPath(kUnfinishedPath);
        if (!g_cls) {
            Unmeasured("walls", "the unfinished wall class did not load");
            g_step = Step::End;
            return Res::Done;
        }
        g_step = Step::Unfinished;
        return Res::Working;
    case Step::Unfinished: {
        void* u = SpawnUnfinished("W1", -2);
        if (!u) {
            Unmeasured("m4-unfinished", "the unfinished wall did not spawn");
        } else {
            g_unfinished.Set(u);
            SayUnfinished("unfinished wall (addWall recipe)", u);
            SayRecordOf("unfinished wall", u);
        }
        g_step = Step::Built;
        return Res::Working;
    }
    case Step::Built: {
        void* u = SpawnUnfinished("W2", -3);
        SnapshotWalls(g_wallsBefore);
        void* fn = FnOf(u, L"buildWall");
        ue_wrap::ParamFrame f(fn);
        if (!u || !fn || !f.valid() || !f.Set<bool>(L"isCheat", true) || !ue_wrap::Call(u, f)) {
            Unmeasured("m4-built", "buildWall(true) did not run on a second unfinished wall");
            g_step = Step::Level;
            return Res::Working;
        }
        g_builtTick = PumpTick();
        Info("built wall: buildWall(true) returned on W2, unfinished wall live=%d", R::IsLive(u) ? 1 : 0);
        g_step = Step::FindBuilt;
        return Res::Working;
    }
    case Step::FindBuilt: {
        void* w = NewWall();
        if (w) {
            g_built.Set(w);
            SayWall("built wall (buildWall cheat path)", w);
            SayRecordOf("built wall", w);
            g_step = Step::Level;
        } else if (PumpTick() - g_builtTick >= kFindBoundTicks) {
            Unmeasured("m4-built", "no new customWall_C appeared within %u ticks of buildWall", kFindBoundTicks);
            g_step = Step::Level;
        }
        return Res::Working;
    }
    case Step::Level:
        SayLevel();
        g_step = Step::Apply;
        return Res::Working;
    case Step::Apply:
        ApplyWall();
        g_step = Step::End;
        return Res::Done;
    default:
        return Res::Done;
    }
}

void ResetWalls() {
    g_step = Step::Setup;
    g_setupTick = g_builtTick = 0;
    g_cls = nullptr;
    g_unfinished.Reset();
    g_built.Reset();
    g_wallsBefore.clear();
}

}  // namespace coop::dev::build_state_probe::detail
