// coop/dev/build_state_probe_nail.cpp -- the building-state probe's nail acts, run by the host: a nail put in the way the
// nailgun's projectile does it (a deferred spawn with a length, then nailNail) and the way the held nail does it (a
// deferred spawn, then attach); three breaks; a record with `broken` set applied to a live nail. See
// coop/dev/build_state_probe.h.

#include "build_state_probe_detail.h"

#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/engine/engine.h"

#include <cstdint>
#include <cstdio>

namespace coop::dev::build_state_probe::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace SR = ue_wrap::save_record;

constexpr const wchar_t* kNailPath = L"/Game/objects/nail.nail_C";
constexpr const wchar_t* kBoxPath = L"/Game/objects/prop_box.prop_box_C";
constexpr const wchar_t* kBrokenBody =
    L"BndEvt__PhysicsConstraint_K2Node_ComponentBoundEvent_0_ConstraintBrokenSignature__DelegateSignature";
constexpr float    kTipGapCm = 1.f;       // a nail's tip starts this far before the first prop's face, as the held verb's does
constexpr float    kPropGapCm = 1.f;      // the second prop of a pair stands this far past the first
constexpr float    kTailCm = 10.f;        // the projectile verb's length reaches this far past the second prop
constexpr float    kDamage = 100.f;
constexpr uint32_t kSettleTicks = 60;     // an act's window: the samples it takes are at +1 and at this many ticks
constexpr uint32_t kSetupBoundTicks = 3000;

enum class Step : uint8_t {
    Setup, ProjectileNail, ProjectileWait, HeldNail, HeldWait, BreakConstraint, BreakConstraintWait, BreakBody, BreakBodyWait,
    NailDamage, NailDamageWait, ApplyRecord, ApplyRecordWait, End
};

Step     g_step = Step::Setup;
uint32_t g_t0 = 0;
uint32_t g_setupTick = 0;
bool     g_sampled = false;
uint32_t g_firesBefore = 0;
void*    g_nailCls = nullptr;
void*    g_boxCls = nullptr;
ue_wrap::FVector      g_at{}, g_forward{};
ue_wrap::CachedObjRef g_n1, g_n2, g_n3, g_n4, g_n5;

}  // namespace

bool MakePair(void* boxCls, const ue_wrap::FVector& at, const char* tag, Pair& p) {
    p.a = E::SpawnActor(boxCls, at);
    ue_wrap::FVector ext{};
    if (!p.a || !E::GetActorBounds(p.a, true, p.centreA, ext) || !(ext.X > 1.f)) return false;
    p.halfX = ext.X;
    p.b = E::SpawnActor(boxCls, {at.X + 2.f * ext.X + kPropGapCm, at.Y, at.Z});
    if (!p.b) return false;
    char name[16];
    std::snprintf(name, sizeof(name), "%sA", tag);
    Label(p.a, name);
    std::snprintf(name, sizeof(name), "%sB", tag);
    Label(p.b, name);
    ue_wrap::FVector cb{}, eb{};
    E::GetActorBounds(p.b, true, cb, eb);
    Info("pair %s: props stand centres (%.1f,%.1f,%.1f) and (%.1f,%.1f,%.1f), half extents x=%.1f/%.1f", tag,
         static_cast<double>(p.centreA.X), static_cast<double>(p.centreA.Y), static_cast<double>(p.centreA.Z),
         static_cast<double>(cb.X), static_cast<double>(cb.Y), static_cast<double>(cb.Z), static_cast<double>(ext.X),
         static_cast<double>(eb.X));
    return true;
}

void* SpawnNail(void* nailCls, const char* label, const ue_wrap::FVector& loc, float length, const ue_wrap::FRotator& rot) {
    void* nail = E::BeginDeferredSpawn(nailCls, loc, rot);
    if (!nail) return nullptr;
    Label(nail, label);
    if (length > 0.f && !WriteFloatField(nail, L"length", length)) Warn("nail %s: no `length` field to write", label);
    if (!E::FinishDeferredSpawn(nail, loc, rot)) return nullptr;
    return nail;
}

bool CallVerb(void* nail, const wchar_t* name, bool& fail) {
    void* fn = FnOf(nail, name);
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<bool>(L"a", false);
    if (!ue_wrap::Call(nail, f)) return false;
    fail = f.Get<bool>(L"fail");
    return true;
}

void SaySegment(void* nail) {
    void* fn = FnOf(nail, L"n");
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !ue_wrap::Call(nail, f)) {
        Info("segment of %s: n() did not answer", LabelOf(nail).c_str());
        return;
    }
    const ue_wrap::FVector a = f.Get<ue_wrap::FVector>(L"A"), b = f.Get<ue_wrap::FVector>(L"B");
    Info("segment of %s: from (%.1f,%.1f,%.1f) to (%.1f,%.1f,%.1f)", LabelOf(nail).c_str(), static_cast<double>(a.X),
         static_cast<double>(a.Y), static_cast<double>(a.Z), static_cast<double>(b.X), static_cast<double>(b.Y),
         static_cast<double>(b.Z));
}

bool NailThePair(const char* act, const char* label, void* nailCls, const Pair& p, void*& nail) {
    ue_wrap::FVector ca{}, ea{}, cb{}, eb{};
    if (!p.a || !p.b || !E::GetActorBounds(p.a, true, ca, ea) || !E::GetActorBounds(p.b, true, cb, eb) || !(ea.X > 1.f)) {
        Unmeasured(act, "the two props are not there to nail (a=%d b=%d)", p.a ? 1 : 0, p.b ? 1 : 0);
        return false;
    }
    const float length = kTipGapCm + (cb.X - ca.X) + 2.f * ea.X + kTailCm;
    nail = SpawnNail(nailCls, label, {ca.X - ea.X - kTipGapCm, ca.Y, ca.Z}, length);
    if (!nail) {
        Unmeasured(act, "the nail did not spawn");
        return false;
    }
    Event("act %s: %s spawned at %s", act, label, TransformOf(nail).c_str());
    SaySegment(nail);
    bool fail = false;
    if (!CallVerb(nail, L"nailNail", fail)) {
        Unmeasured(act, "nailNail did not run on %s", label);
        return false;
    }
    Event("act %s: nailNail returned fail=%d, intended ends %s and %s: %s", act, fail ? 1 : 0, LabelOf(p.a).c_str(),
          LabelOf(p.b).c_str(), NailState(nail).c_str());
    return true;
}

bool PutHeldNail(const char* act, const char* tag, void* nailCls, void* boxCls, const ue_wrap::FVector& at, void*& nail,
                 void*& box) {
    box = E::SpawnActor(boxCls, at);
    ue_wrap::FVector c{}, ext{};
    if (!box || !E::GetActorBounds(box, true, c, ext) || !(ext.X > 1.f)) {
        Unmeasured(act, "the prop did not stand");
        return false;
    }
    char name[16];
    std::snprintf(name, sizeof(name), "%sA", tag);
    Label(box, name);
    nail = SpawnNail(nailCls, tag, {c.X - ext.X - kTipGapCm, c.Y, c.Z}, 0.f);
    if (!nail) {
        Unmeasured(act, "the nail did not spawn");
        return false;
    }
    Event("act %s: %s spawned at %s, prop half extent x=%.1f", act, tag, TransformOf(nail).c_str(), static_cast<double>(ext.X));
    SaySegment(nail);
    bool fail = false;
    if (!CallVerb(nail, L"attach", fail)) {
        Unmeasured(act, "attach did not run on %s", tag);
        return false;
    }
    Event("act %s: attach returned fail=%d: %s", act, fail ? 1 : 0, NailState(nail).c_str());
    return true;
}

namespace {

void Begin(uint32_t& t0) {
    t0 = PumpTick();
    g_sampled = false;
}

// An act's window: the nail read at +1 and at the last tick. True when the window is over.
bool Window(const char* act, void* nail) {
    const uint32_t dt = PumpTick() - g_t0;
    if (!g_sampled && dt >= 1) {
        Event("sample %s +%u: %s breakBodyFires=+%u", act, dt, NailState(nail).c_str(), BreakBodyFires() - g_firesBefore);
        g_sampled = true;
    }
    if (dt < kSettleTicks) return false;
    Event("sample %s +%u: %s breakBodyFires=+%u", act, dt, NailState(nail).c_str(), BreakBodyFires() - g_firesBefore);
    return true;
}

// A nail the two-prop way: two props stand, then the nail goes through them.
bool PutProjectileNail(const char* act, const char* label, const char* tag, int lane, ue_wrap::CachedObjRef& slot) {
    Pair p;
    if (!MakePair(g_boxCls, Spot(g_at, g_forward, lane), tag, p)) {
        Unmeasured(act, "the two props did not stand (a=%d b=%d half=%.1f)", p.a ? 1 : 0, p.b ? 1 : 0,
                   static_cast<double>(p.halfX));
        return false;
    }
    void* nail = nullptr;
    if (!NailThePair(act, label, g_nailCls, p, nail)) return false;
    slot.Set(nail);
    return true;
}

bool PutHeldNailN2(const char* act) {
    void* nail = nullptr;
    void* box = nullptr;
    const bool ok = PutHeldNail(act, "N2", g_nailCls, g_boxCls, Spot(g_at, g_forward, 1), nail, box);
    if (nail) g_n2.Set(nail);
    return ok;
}

// The constraint component's own BreakConstraint, called directly.
void BreakByConstraint() {
    void* nail = g_n3.Get();
    void* c = ReadObjectField(nail, L"PhysicsConstraint");
    void* fn = FnOf(c, L"BreakConstraint");
    ue_wrap::ParamFrame f(fn);
    Event("act m2b: before BreakConstraint: %s", NailState(nail).c_str());
    if (!fn || !f.valid() || !ue_wrap::Call(c, f)) {
        Unmeasured("m2b", "BreakConstraint did not run (constraint=%d fn=%d)", c ? 1 : 0, fn ? 1 : 0);
        return;
    }
    Event("act m2b: after BreakConstraint: %s breakBodyFires=+%u", NailState(nail).c_str(), BreakBodyFires() - g_firesBefore);
}

// The nail's own body for a broken constraint, called as the engine's delegate would call it.
void BreakByBody() {
    void* nail = g_n4.Get();
    void* fn = FnOf(nail, kBrokenBody);
    ue_wrap::ParamFrame f(fn);
    Event("act m2a: before the constraint-broken body: %s", NailState(nail).c_str());
    if (!fn || !f.valid() || !f.Set<int32_t>(L"ConstraintIndex", 0) || !ue_wrap::Call(nail, f)) {
        Unmeasured("m2a", "the constraint-broken body did not run");
        return;
    }
    Event("act m2a: after the body: %s breakBodyFires=+%u", NailState(nail).c_str(), BreakBodyFires() - g_firesBefore);
}

// The nail's own addDamage, the function the game's damage routes call on a nail.
void DamageNail() {
    void* nail = g_n5.Get();
    void* fn = FnOf(nail, L"addDamage");
    ue_wrap::ParamFrame f(fn);
    Event("act m2c: before addDamage: %s", NailState(nail).c_str());
    if (!fn || !f.valid() || !f.Set<float>(L"damage", kDamage) || !ue_wrap::Call(nail, f)) {
        Unmeasured("m2c", "addDamage did not run");
        return;
    }
    Event("act m2c: after addDamage: %s live=%d", NailState(nail).c_str(), g_n5.Alive() ? 1 : 0);
}

// A record of the intact nail N1, `broken` set, applied through the nail's own loadData; then the game's own load tail.
void ApplyBrokenRecord() {
    void* nail = g_n1.Get();
    void* getFn = FnOf(nail, L"getData");
    void* loadFn = FnOf(nail, L"loadData");
    SR::SaveRecord rec;
    if (!nail || !getFn || !loadFn || !SR::CaptureRecordVia(nail, getFn, rec)) {
        Unmeasured("m5-nail", "no live N1 or its record could not be read");
        return;
    }
    SayRecord("N1 captured", rec);
    if (rec.bools.empty() || rec.bools[0].size() < 3) {
        Unmeasured("m5-nail", "the record's bools group is not {broken, static, nailed}");
        return;
    }
    Event("act m5-nail: before loadData: %s", NailState(nail).c_str());
    rec.bools[0][0] = 1;
    if (!SR::ApplyRecordVia(nail, loadFn, rec, SR::ClassLoad::Immediate)) {
        Unmeasured("m5-nail", "loadData did not run");
        return;
    }
    Event("act m5-nail: after loadData(broken=1): %s breakBodyFires=+%u", NailState(nail).c_str(),
          BreakBodyFires() - g_firesBefore);
    void* keysFn = FnOf(nail, L"processKeys");
    ue_wrap::ParamFrame f(keysFn);
    if (!keysFn || !f.valid() || !ue_wrap::Call(nail, f)) {
        Unmeasured("m5-nail", "processKeys did not run");
        return;
    }
    Event("act m5-nail: processKeys returned, the nail's own tail follows: %s", NailState(nail).c_str());
}

}  // namespace

Res TickNails() {
    switch (g_step) {
    case Step::Setup:
        if (g_setupTick == 0) g_setupTick = PumpTick();
        if (!Anchor(g_at, g_forward)) {
            if (PumpTick() - g_setupTick < kSetupBoundTicks) return Res::Working;
            Unmeasured("nails", "the client's puppet was never placed");
            g_step = Step::End;
            return Res::Done;
        }
        g_nailCls = ue_wrap::asset_load::LoadObjectByPath(kNailPath);
        g_boxCls = ue_wrap::asset_load::LoadObjectByPath(kBoxPath);
        if (!g_nailCls || !g_boxCls) {
            Unmeasured("nails", "a class did not load (nail=%d box=%d)", g_nailCls ? 1 : 0, g_boxCls ? 1 : 0);
            g_step = Step::End;
            return Res::Done;
        }
        g_step = Step::ProjectileNail;
        return Res::Working;
    case Step::ProjectileNail:
        g_firesBefore = BreakBodyFires();
        Begin(g_t0);
        g_step = PutProjectileNail("m1a", "N1", "N1", 0, g_n1) ? Step::ProjectileWait : Step::HeldNail;
        return Res::Working;
    case Step::ProjectileWait:
        if (Window("m1a", g_n1.Get())) g_step = Step::HeldNail;
        return Res::Working;
    case Step::HeldNail:
        g_firesBefore = BreakBodyFires();
        Begin(g_t0);
        g_step = PutHeldNailN2("m1b") ? Step::HeldWait : Step::BreakConstraint;
        return Res::Working;
    case Step::HeldWait:
        if (Window("m1b", g_n2.Get())) g_step = Step::BreakConstraint;
        return Res::Working;
    case Step::BreakConstraint:
        g_firesBefore = BreakBodyFires();
        Begin(g_t0);
        if (PutProjectileNail("m2b-put", "N3", "N3", 2, g_n3)) {
            BreakByConstraint();
            g_step = Step::BreakConstraintWait;
        } else {
            g_step = Step::BreakBody;
        }
        return Res::Working;
    case Step::BreakConstraintWait:
        if (Window("m2b", g_n3.Get())) g_step = Step::BreakBody;
        return Res::Working;
    case Step::BreakBody:
        g_firesBefore = BreakBodyFires();
        Begin(g_t0);
        if (PutProjectileNail("m2a-put", "N4", "N4", 3, g_n4)) {
            BreakByBody();
            g_step = Step::BreakBodyWait;
        } else {
            g_step = Step::NailDamage;
        }
        return Res::Working;
    case Step::BreakBodyWait:
        if (Window("m2a", g_n4.Get())) g_step = Step::NailDamage;
        return Res::Working;
    case Step::NailDamage:
        g_firesBefore = BreakBodyFires();
        Begin(g_t0);
        if (PutProjectileNail("m2c-put", "N5", "N5", 4, g_n5)) {
            DamageNail();
            g_step = Step::NailDamageWait;
        } else {
            g_step = Step::ApplyRecord;
        }
        return Res::Working;
    case Step::NailDamageWait:
        if (Window("m2c", g_n5.Get())) g_step = Step::ApplyRecord;
        return Res::Working;
    case Step::ApplyRecord:
        g_firesBefore = BreakBodyFires();
        Begin(g_t0);
        ApplyBrokenRecord();
        g_step = Step::ApplyRecordWait;
        return Res::Working;
    case Step::ApplyRecordWait:
        if (Window("m5-nail", g_n1.Get())) g_step = Step::End;
        return Res::Working;
    default:
        return Res::Done;
    }
}

void ResetNails() {
    g_step = Step::Setup;
    g_t0 = g_setupTick = 0;
    g_sampled = false;
    g_firesBefore = 0;
    g_nailCls = g_boxCls = nullptr;
    g_n1.Reset();
    g_n2.Reset();
    g_n3.Reset();
    g_n4.Reset();
    g_n5.Reset();
}

}  // namespace coop::dev::build_state_probe::detail
