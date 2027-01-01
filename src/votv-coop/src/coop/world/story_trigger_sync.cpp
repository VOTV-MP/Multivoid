// coop/world/story_trigger_sync.cpp -- see coop/world/story_trigger_sync.h.
//
// 0.9.0n. trigger_bloodSkeleton_C.runTrigger spawns a bloodSkeletonSpawner_C, which leaves a decal_skeletonBlood_C, and
// destroys itself. stepper_C.runTrigger sets `walking` and walks `walkPath` from its first point; the path is saved with
// the stepper and setPath has no caller in the level's dumps, so its first point names a stepper on every machine.
// roz_anim_C.runTrigger does nothing once wound up, active or gone; its sphere's overlap by a mainPlayer_C waits 3 s and
// only then turns the sphere off and plays the attack, so the entry itself leaves no mark on the ship.

#include "coop/world/story_trigger_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // event_refusal_off, story_trigger_red: the drill's reds
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/stepper.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/roz_ship.h"
#include "ue_wrap/world/world_instances.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <string>

namespace coop::story_trigger_sync {
namespace {

namespace E   = ue_wrap::engine;
namespace N   = coop::net;
namespace R   = ue_wrap::reflection;
namespace Roz = ue_wrap::roz_ship;
namespace sg  = ue_wrap::script_gate;

UE_FACT_FN(kRowBlood, "story_trigger_sync", L"trigger_bloodSkeleton_C", L"runTrigger", Declared);
UE_FACT_FN(kRowStepper, "story_trigger_sync", L"stepper_C", L"runTrigger", Declared);
UE_FACT_FN(kRowRoz, "story_trigger_sync", L"roz_anim_C", L"runTrigger", Declared);
UE_FACT_FN(kRowRozAttack, "story_trigger_sync", L"roz_anim_C",
           L"BndEvt__Sphere_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);

constexpr int   kTagBase = 0x53545247;   // 'STRG', then the row
constexpr float kMatchCm = 100.f;        // a stepper is the one whose name point is nearest the host's, this near
constexpr int32_t kMaxOfClass = 64;

struct Watched {
    const ue_wrap::facts::Function* row;
    const wchar_t* cls;
    uint32_t cue;
    bool several;   // the level places more than one: matched by its name point
};
const Watched kWatched[] = {
    {&kRowBlood, L"trigger_bloodSkeleton_C", kCueBloodSkeleton, false},
    {&kRowStepper, L"stepper_C", kCueStepper, true},
    {&kRowRoz, L"roz_anim_C", kCueRozShip, false},
    {&kRowRozAttack, L"roz_anim_C", kCueRozAttack, false},
};
constexpr int kCount = static_cast<int>(sizeof(kWatched) / sizeof(kWatched[0]));

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
bool g_replaying = false;   // CLIENT: the run is the cue's own
ue_wrap::CachedObjRef g_entered;  // HOST: the ship a player came into, kept for a joiner until the session's end
uint32_t g_sent = 0, g_ran = 0, g_refused = 0;
uint32_t g_attacks = 0;     // CLIENT: the attack cues run here

N::Session* Running(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

// The point that names `object` on every machine: a stepper's walk's first point, else where it stands.
bool NamePoint(const Watched& w, void* object, ue_wrap::FVector& out) {
    return (w.several && ue_wrap::stepper::PathStart(object, out)) || E::TryGetActorLocation(object, out);
}

// The object of `w` this machine holds: the one named nearest `at` within the match, or the only one.
void* Mine(const Watched& w, const ue_wrap::FVector& at) {
    void* found[kMaxOfClass];
    const int32_t n = ue_wrap::world_instances::Find(w.cls, found, kMaxOfClass);
    if (!w.several) return n > 0 ? found[0] : nullptr;
    void* best = nullptr;
    float bestSq = kMatchCm * kMatchCm;
    for (int32_t i = 0; i < n; ++i) {
        ue_wrap::FVector p{};
        if (!NamePoint(w, found[i], p)) continue;
        const float dx = p.X - at.X, dy = p.Y - at.Y, dz = p.Z - at.Z, sq = dx * dx + dy * dy + dz * dz;
        if (sq > bestSq) continue;
        bestSq = sq;
        best = found[i];
    }
    return best;
}

void Send(N::Session& s, uint32_t cue, const ue_wrap::FVector& at, int slot) {
    N::EventCuePayload p{};
    p.cueId = cue;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                             : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    if (ok) ++g_sent;
}

// The ship's sphere also hears props and creatures, which its body ignores.
bool PlayerEntered(const sg::Call& c) {
    static R::ParamOffset sOther{L"OtherActor"};
    const int32_t off = sOther.Of(c.function);
    if (off < 0 || !c.locals) return false;
    void* const other = *reinterpret_cast<void* const*>(c.locals + off);
    return other && R::IsLive(other) && R::ClassNameOf(other) == L"mainPlayer_C";
}

// Before the body: the blood skeleton's destroys its own object.
sg::Verdict OnRunPre(const sg::Call& c) {
    const int i = c.tag - kTagBase;
    if (i < 0 || i >= kCount || !c.object || g_replaying) return sg::Verdict::Run;
    const Watched& w = kWatched[i];
    if (w.cue == kCueRozAttack && !PlayerEntered(c)) return sg::Verdict::Run;
    if (Running(N::Role::Client)) {
        static const bool red = coop::config::ResolveFlag(coop::config_registry::rows::event_refusal_off);
        if (red) return sg::Verdict::Run;
        if (++g_refused <= 8) UE_LOGI("story_trigger: CLIENT this machine's own run of %ls refused -- the host's runs", w.cls);
        return sg::Verdict::Cancel;
    }
    N::Session* const s = Running(N::Role::Host);
    if (!s) return sg::Verdict::Run;
    if (w.cue == kCueRozAttack) g_entered.Set(c.object);
    ue_wrap::FVector at{};
    if (!s->connected() || !NamePoint(w, c.object, at)) return sg::Verdict::Run;
    Send(*s, w.cue, at, -1);
    UE_LOGI("story_trigger: HOST %ls runs at (%.0f, %.0f, %.0f) -- cue %u sent to every client", w.cls, at.X, at.Y, at.Z, w.cue);
    return sg::Verdict::Run;
}

// CLIENT, [dev]: the drill's red of one leg, whose cue runs nothing here.
bool CueIsRed(uint32_t cue) {
    static const std::string s_red = coop::config::ResolveEnum(coop::config_registry::rows::story_trigger_red);
    return (s_red == "stepper" && cue == kCueStepper) || (s_red == "ship" && cue == kCueRozShip) ||
           (s_red == "attack" && cue == kCueRozAttack);
}

bool BloodStands(void** decal) { return ue_wrap::world_instances::Find(L"decal_skeletonBlood_C", decal, 1) > 0; }

bool RunHere(const Watched& w, void* object) {
    // A joiner's save brings the blood, while its level places the trigger again.
    if (void* decal[1]; w.cue == kCueBloodSkeleton && BloodStands(decal)) return false;
    if (w.cue == kCueRozAttack) {
        Roz::State st;
        if (!Roz::Read(object, st) || st.gone) return false;
        return Roz::CallSphereEntered(object, coop::players::Registry::Get().Local());
    }
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(object), L"runTrigger"));
    return f.valid() && f.Set<void*>(L"owner", nullptr) && f.Set<int32_t>(L"index", 0) && ue_wrap::Call(object, f);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    for (int i = 0; i < kCount; ++i)
        if (!sg::WatchName(*kWatched[i].row, kTagBase + i, &OnRunPre, nullptr))
            UE_LOGE("story_trigger: the watch on %ls::%ls was refused", kWatched[i].row->Class(), kWatched[i].row->Name());
    UE_LOGI("story_trigger: the blood skeleton, the steppers and the Rozital ship are watched");
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId < kCueBloodSkeleton || p.cueId > kCueRozAttack) return false;
    if (!Running(N::Role::Client) || !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return true;
    for (const Watched& w : kWatched) {
        if (w.cue != p.cueId) continue;
        void* const object = Mine(w, ue_wrap::FVector{p.x, p.y, p.z});
        g_replaying = true;
        const bool ran = object && !CueIsRed(w.cue) && RunHere(w, object);
        g_replaying = false;
        if (ran) ++g_ran;
        if (ran && w.cue == kCueRozAttack) ++g_attacks;
        UE_LOGI("story_trigger: CLIENT the host's %ls ran (cue %u) -- run here (found=%d ran=%d)", w.cls, w.cue, object ? 1 : 0,
                ran ? 1 : 0);
        break;
    }
    return true;
}

void SendJoin(int slot) {
    N::Session* const s = Running(N::Role::Host);
    if (!s) return;
    // The blood, for a joiner whose save was taken before it.
    void* one[1];
    ue_wrap::FVector at{};
    if (BloodStands(one) && E::TryGetActorLocation(one[0], at)) {
        Send(*s, kCueBloodSkeleton, at, slot);
        UE_LOGI("story_trigger: HOST the skeleton's blood sent to the joiner in slot %d", slot);
    }
    Roz::State st;
    if (ue_wrap::world_instances::Find(L"roz_anim_C", one, 1) == 0 || !Roz::Read(one[0], st) ||
        !E::TryGetActorLocation(one[0], at))
        return;
    const bool attacked = st.gone || g_entered.Is(one[0]);
    if (!attacked && !st.active && st.windup <= 0.f) return;
    Send(*s, attacked ? kCueRozAttack : kCueRozShip, at, slot);
    UE_LOGI("story_trigger: HOST the Rozital ship (%s) sent to the joiner in slot %d",
            st.gone ? "gone" : attacked ? "attacking" : "wound up", slot);
}

uint32_t AttacksRunHere() { return g_attacks; }

void OnDisconnect() {
    if (g_sent || g_ran || g_refused)
        UE_LOGI("story_trigger: session end -- sent %u, run here %u, own runs refused %u", g_sent, g_ran, g_refused);
    g_sent = g_ran = g_refused = g_attacks = 0;
    g_replaying = false;
    g_entered.Reset();
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::story_trigger_sync
