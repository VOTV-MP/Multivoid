// coop/dev/shrimp_eater_drill.cpp -- see coop/dev/shrimp_eater_drill.h.

#include "coop/dev/shrimp_eater_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"  // StartBackgroundWalk: to the bed
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/shrimp_eater.h"

#include "ue_wrap/actors/inventory.h"  // ResolveSaveSlot: the reputation calcRep reads
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/daynightcycle.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>

namespace coop::dev::shrimp_eater_drill {
namespace {

namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace DC  = coop::dev::drill_chat;
namespace DNC = ue_wrap::daynightcycle;
namespace RV  = coop::rig_verdict;
namespace SE  = coop::shrimp_eater;
using ue_wrap::FVector;
using RV::Outcome;

constexpr const char* kVerdict = "shrimp-eater";
constexpr const char* kHead    = "[SHRIMP-DRILL] ";

constexpr float    kBehindCm   = 300.f;    // leg 1: behind the guest's back
constexpr float    kAheadCm    = 4000.f;   // leg 2: in front of the guest
constexpr float    kFarCm      = 15000.f;  // legs 2, 3 and twice: from both players
constexpr float    kGameNearCm = 10000.f;  // the game's own 100 m from the last spot
constexpr float    kOwnLastCm  = 9500.f;   // leg 4: the host's last spot, inside 100 m of the guest
constexpr float    kOwnCm      = 11000.f;  // leg 4: the shrimp, past 100 m of the guest
constexpr float    kApartCm    = 3000.f;   // leg twice: A from leg 3's spot, whose packs stay counted
constexpr float    kPackCm     = 1000.f;   // how far from the spot, flat, an eaten shrimp's empty pack still counts
constexpr float    kCopyCm     = 300.f;    // how far from the spot, flat, the drill's shrimp is looked for
constexpr float    kBedReachCm = 150.f;
constexpr float    kBedOffCm   = 500.f;
constexpr int      kWalkSeconds = 90;
constexpr float    kPuppetCm   = 200.f;    // the puppet against what the guest says of itself
constexpr float    kPuppetDot  = 0.9f;
constexpr float    kBehindDot  = 0.3f;     // the most of the guest's aim that leaves a shrimp out of sight
constexpr int      kDay        = 13;       // the eater starts after day 10
constexpr uint64_t kStepBoundMs = 120000;  // any step to its event; past it the run says INVALID
constexpr uint64_t kCountEvery = 15;       // ticks between counts of the packs

bool On() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::shrimp_eater_drill) == "run";
    return on;
}

std::string Fmt(const char* fmt, ...) {
    char b[192];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(b, sizeof(b), fmt, args);
    va_end(args);
    return b;
}

float Dist(const FVector& a, const FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}
float FlatDist(const FVector& a, const FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }
bool At(void* a, FVector& out) { return a && R::IsLive(a) && E::TryGetActorLocation(a, out); }
FVector Forward(float yawDeg, float pitchDeg) {
    const float y = yawDeg * 3.14159265f / 180.f, p = pitchDeg * 3.14159265f / 180.f;
    return {std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
}
// A spot `cm` away from `from`, flat, at `yawDeg`.
FVector Along(const FVector& from, float yawDeg, float cm) {
    const FVector f = Forward(yawDeg, 0.f);
    return {from.X + f.X * cm, from.Y + f.Y * cm, from.Z};
}
// A spot `cm` along the aim from the eye.
FVector Ahead(const FVector& eye, const FVector& aim, float cm) {
    return {eye.X + aim.X * cm, eye.Y + aim.Y * cm, eye.Z + aim.Z * cm};
}
float YawOf(const FVector& d) { return std::atan2(d.Y, d.X) * 180.f / 3.14159265f; }
float ViewDot(const FVector& eye, const FVector& aim, const FVector& at) {
    const float d = Dist(eye, at);
    return d < 1.f ? 1.f : (aim.X * (at.X - eye.X) + aim.Y * (at.Y - eye.Y) + aim.Z * (at.Z - eye.Z)) / d;
}

template <class T>
T* Field(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off < 0 ? nullptr : reinterpret_cast<T*>(static_cast<uint8_t*>(obj) + off);
}

void* Eater() {
    for (void* o : R::FindObjectsByClass(L"shrimpEaterMaster_C"))
        if (o && R::IsLive(o)) return o;
    return nullptr;
}

bool WriteLast(void* eater, const FVector& spot) {
    FVector* const last = Field<FVector>(eater, L"lastloc");
    if (last) *last = spot;
    return last != nullptr;
}

// The Arirals' reputation handler's calcRep, which picks the eat's branch; -1 when it cannot be read.
int CalcRep() {
    void** const handler = Field<void*>(ue_wrap::world_singleton::Gamemode(), L"ariralRepHandler");
    if (!handler || !*handler || !R::IsLive(*handler)) return -1;
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(*handler), L"calcRep"));
    if (!f.valid() || !ue_wrap::Call(*handler, f)) return -1;
    return f.Get<int32_t>(L"ReturnValue");
}

// The eat the eater's timer calls, through the lane's gate. The cycle's named clock reads the day the eater starts on
// for this one call, written and put back in one game-thread step: no tick sees it, so no story event comes due and the
// timer's own eats keep the real day.
bool CallEat(void* eater) {
    int32_t* const timeZ = Field<int32_t>(DNC::Cycle(), L"timeZ");   // hour, minute, day number
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(eater), L"eat"));
    if (!timeZ || !f.valid()) return false;
    const int32_t was = timeZ[2];
    timeZ[2] = kDay;
    const bool ran = ue_wrap::Call(eater, f);
    timeZ[2] = was;
    return ran;
}

// The same with the reputation for which calcRep answers 0, so the one call makes both its attempts. calcRep only
// reads it, and it is put back in the same step, before the handler's tick can tell anyone.
bool CallEatTwice(void* eater) {
    float* const rep = Field<float>(ue_wrap::inventory::ResolveSaveSlot(), L"arirReputation");
    if (!rep) return false;
    const float was = *rep;
    *rep = -100.f;
    const bool ran = CalcRep() == 0 && CallEat(eater);
    *rep = was;
    return ran;
}

// The game skips a shrimp at or below 0 C, which a new one reads until its first food tick (a copy: its first state).
bool Warm(void* shrimp, float& celsius) {
    const float* const c = Field<float>(shrimp, L"celsius");
    if (!c) return false;
    celsius = *c;
    return celsius > 0.f && celsius < 60.f;
}

// The game's own test, in the last 5 s on this screen; an unread answer counts as rendered.
bool Rendered(void* actor) {
    bool out = false;
    return !E::TryWasRecentlyRendered(actor, 5.f, out) || out;
}

// The empty shrimp packs (prop_C named shrimp_e) round a spot, flat.
int CountPacks(const FVector& spot) {
    int n = 0;
    for (void* o : R::FindObjectsByClass(L"prop_C")) {
        FVector at{};
        if (At(o, at) && FlatDist(at, spot) <= kPackCm && ue_wrap::prop::GetPropNameString(o) == L"shrimp_e") ++n;
    }
    return n;
}

void* ShrimpAt(const FVector& spot) {
    for (void* o : R::FindObjectsByClass(L"prop_food_shrimp_C")) {
        FVector at{};
        if (At(o, at) && FlatDist(at, spot) <= kCopyCm) return o;
    }
    return nullptr;
}

// The gamemode's `shrimps`, the packs the eater picks from.
struct Arr { void** data; int32_t num; int32_t max; };
const Arr* Shrimps() { return Field<Arr>(ue_wrap::world_singleton::Gamemode(), L"shrimps"); }
int WorldShrimps() { return Shrimps() ? Shrimps()->num : -1; }

// The ground under a far spot, a metre above it, so the eaten shrimp's pack lands.
bool Ground(void* ctx, FVector& p) {
    ue_wrap::trace::Hit hit{};
    const FVector top{p.X, p.Y, p.Z + 20000.f}, bottom{p.X, p.Y, p.Z - 30000.f};
    if (!ue_wrap::trace::LineHitStatDyn(ctx, top, bottom, &hit) || !hit.blocked) return false;
    p.Z = hit.point.Z + 100.f;
    return true;
}

// The shrimp an eat from `spot` would take, as the game picks it: the nearest of `shrimps` but `skip`; or null.
void* NearestShrimp(const FVector& spot, const void* skip = nullptr) {
    const Arr* const a = Shrimps();
    void* nearest = nullptr;
    float best = 1e30f;
    for (int32_t i = 0; a && a->data && i < a->num; ++i) {
        FVector at{};
        if (a->data[i] == skip || !At(a->data[i], at)) continue;
        const float d = Dist(at, spot);
        if (d < best) { best = d; nearest = a->data[i]; }
    }
    return nearest;
}

// A shrimp pinned before its init: frozen, so it stays on its spot.
void Pin(void* /*ctx*/, void* actor) { ue_wrap::prop::WriteFrozen(actor, true); }

void* SpawnShrimp(const FVector& at) { return ue_wrap::item_spawn::Spawn(L"prop_food_shrimp_C", at, &Pin, nullptr); }

enum class HostStep : uint8_t {
    Arm, Lay1, Leg1, Lay2, Leg2, Spot3, Base3, Leg3, Guest3, Lay4, Guest4, LayTwice, Twice, Done
};
enum class GuestStep : uint8_t { Arm, Walk, Spot3, Seen3, Ate3, Lay4, Ready4, Done };
HostStep  g_host = HostStep::Arm;
GuestStep g_guest = GuestStep::Arm;
uint64_t  g_stepMs = 0;
uint64_t  g_frame = 0;
ue_wrap::CachedObjRef g_eater;
ue_wrap::CachedObjRef g_shrimp;  // HOST: this leg's shrimp (leg twice: A); GUEST: its copy of leg 4's
ue_wrap::CachedObjRef g_second;  // HOST: leg twice's B
FVector g_eye{}, g_aim{};        // HOST: the guest's puppet as the lane reads it
FVector g_spot3{};
int     g_base3 = 0;             // the packs round leg 3's spot before its shrimp
bool    g_watch3 = false;        // from then on, a second new pack there fails at once
int     g_worldShrimps = 0;
FVector g_bed{};
std::shared_ptr<coop::director::BackgroundWalk> g_walk;

void Step(HostStep s) { g_host = s; g_stepMs = ::GetTickCount64(); }
void Step(GuestStep s) { g_guest = s; g_stepMs = ::GetTickCount64(); }
bool Expired() { return ::GetTickCount64() - g_stepMs > kStepBoundMs; }
bool Said(const char* line) { return DC::SeenHas(std::string(kHead) + line); }
bool Heard(const char* prefix, std::string& rest) { return DC::SeenRestOf(std::string(kHead) + prefix, &rest); }
bool HeardSpot(const char* prefix, FVector& spot) {
    std::string rest;
    return Heard(prefix, rest) && sscanf_s(rest.c_str(), "%f %f %f", &spot.X, &spot.Y, &spot.Z) == 3;
}

// ---- the host ----

void HostSays(const std::string& what) { DC::Say(std::string(kHead) + "host " + what); }

bool ReadPuppet() {
    coop::RemotePlayer& rp = coop::puppet_drive::Puppet(1);
    if (!rp.valid() || !rp.TryGetEyePosition(g_eye)) return false;
    g_aim = rp.GetLatestAimDirection();
    return true;
}

bool HostAt(FVector& host) { return At(coop::players::Registry::Get().Local(), host); }

// The eater's last spot on the guest: its timer finds the guest near and takes no shrimp.
void ParkEater() { if (void* e = g_eater.Get()) WriteLast(e, g_eye); }

void DropShrimp() {
    if (void* a = g_shrimp.Get()) E::DestroyActor(a);
    if (void* b = g_second.Get()) E::DestroyActor(b);
    g_shrimp.Reset();
    g_second.Reset();
}

void HostEnds(Outcome o, const std::string& why) {
    UE_LOGI("%shost %s: %s", kHead, o == Outcome::Pass ? "PASS" : o == Outcome::Fail ? "FAIL" : "INVALID", why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    DropShrimp();
    ParkEater();
    Step(HostStep::Done);
}

// The drill's shrimp on `spot`, and the eater's last spot written in the same tick, so its timer sees both or neither.
// False, with the run ended, when either fails or a shrimp of the world's lies nearer that last spot.
bool Lay(int leg, const FVector& spot, const FVector& last) {
    void* const a = SpawnShrimp(spot);
    if (!a) {
        HostEnds(Outcome::Invalid, Fmt("leg %d: the shrimp did not spawn", leg));
        return false;
    }
    g_shrimp.Set(a);
    if (!WriteLast(g_eater.Get(), last) || NearestShrimp(last) != a) {
        HostEnds(Outcome::Invalid, Fmt("leg %d: the drill's shrimp is not the nearest to the last spot", leg));
        return false;
    }
    UE_LOGI("%shost: leg %d laid at (%.0f,%.0f,%.0f)", kHead, leg, spot.X, spot.Y, spot.Z);
    return true;
}

// Why `shrimp`, at `at`, is near a player or watched by one; empty when it is alone.
std::string NotAlone(void* shrimp, const FVector& at, const FVector& host) {
    const float dot = ViewDot(g_eye, g_aim, at);
    if (dot <= kBehindDot && Dist(g_eye, at) >= kFarCm && Dist(host, at) >= kFarCm && !Rendered(shrimp)) return {};
    return Fmt("not alone: guest %.0f cm (dot %.2f), host %.0f cm, rendered %d", Dist(g_eye, at), dot, Dist(host, at),
               Rendered(shrimp) ? 1 : 0);
}

// Each leg's staging, read again right before the call. False, with the run ended, when it does not hold.
bool Staged(int leg, void* shrimp) {
    FVector at{}, host{};
    const FVector* const last = Field<FVector>(g_eater.Get(), L"lastloc");
    if (!ReadPuppet() || !At(shrimp, at) || !last || !HostAt(host)) {
        HostEnds(Outcome::Invalid, Fmt("leg %d: the stage could not be read", leg));
        return false;
    }
    std::string why;
    const float dot = ViewDot(g_eye, g_aim, at);
    if (NearestShrimp(*last) != shrimp) why = "the drill's shrimp is no longer the nearest to the last spot";
    else if (leg == 1 && (Dist(g_eye, *last) >= kGameNearCm || Rendered(shrimp)))
        why = "the guest left the shrimp, or the host rendered it";
    else if (leg == 2 && (Dist(g_eye, *last) < kGameNearCm || dot < kPuppetDot))
        why = Fmt("the guest turned away from the shrimp (dot %.2f) or stands by the last spot", dot);
    else if (leg == 3)
        why = NotAlone(shrimp, at, host);
    if (why.empty()) return true;
    HostEnds(Outcome::Invalid, Fmt("leg %d: %s", leg, why.c_str()));
    return false;
}

// Legs 1 and 2: the shrimp is kept, and refused for `want`.
void JudgeKept(int leg, SE::Refusal want, HostStep next) {
    const bool wantNear = want == SE::Refusal::Near;
    const char* const where = wantNear ? "beside the guest" : "in the guest's view";
    uint64_t near0 = 0, view0 = 0;
    if (void* shrimp = g_shrimp.Get()) {
        float c = 0.f;
        if (!Warm(shrimp, c)) {
            if (Expired()) HostEnds(Outcome::Invalid, Fmt("leg %d: the shrimp's temperature stays %.1f C", leg, c));
            return;
        }
        if (!Staged(leg, shrimp)) return;
        near0 = SE::Refusals(SE::Refusal::Near);
        view0 = SE::Refusals(SE::Refusal::InView);
        if (!CallEat(g_eater.Get())) {
            HostEnds(Outcome::Invalid, Fmt("leg %d: eat could not be called", leg));
            return;
        }
    }
    if (!g_shrimp.Get()) {
        HostEnds(Outcome::Fail, Fmt("leg %d: the shrimp %s was eaten", leg, where));
        return;
    }
    const unsigned long long nearMore = SE::Refusals(SE::Refusal::Near) - near0;
    const unsigned long long viewMore = SE::Refusals(SE::Refusal::InView) - view0;
    if (!(wantNear ? nearMore : viewMore)) {
        HostEnds(Outcome::Fail, Fmt("leg %d: kept, but not refused for %s (near +%llu, in view +%llu)", leg,
                                    wantNear ? "near" : "in view", nearMore, viewMore));
        return;
    }
    UE_LOGI("%shost: leg %d ok: the shrimp %s is kept, refused for %s", kHead, leg, where,
            wantNear ? "near" : "in view");
    DropShrimp();
    ParkEater();
    Step(next);
}

void Lay2() {
    FVector host{};
    if (!ReadPuppet() || !HostAt(host)) { HostEnds(Outcome::Invalid, "leg 2: the players could not be read"); return; }
    const FVector spot = Ahead(g_eye, g_aim, kAheadCm);
    void* const a = SpawnShrimp(spot);
    if (!a) { HostEnds(Outcome::Invalid, "leg 2: the shrimp did not spawn"); return; }
    g_shrimp.Set(a);
    // A last spot 150 m from both players whose nearest shrimp is still the drill's, searched from the guest's aim on.
    for (float r : {12000.f, 16000.f, 20000.f, 28000.f, 36000.f}) {
        for (int k = 0; k < 16; ++k) {
            FVector last = Along(spot, YawOf(g_aim) + 22.5f * static_cast<float>(k), r);
            last.Z = g_eye.Z;
            if (Dist(last, g_eye) < kFarCm || Dist(last, host) < kFarCm || NearestShrimp(last) != a) continue;
            if (!WriteLast(g_eater.Get(), last)) { HostEnds(Outcome::Invalid, "leg 2: no last spot to write"); return; }
            UE_LOGI("%shost: leg 2 laid, the last spot %.0f cm from the guest and %.0f from the host", kHead,
                    Dist(last, g_eye), Dist(last, host));
            Step(HostStep::Leg2);
            return;
        }
    }
    HostEnds(Outcome::Invalid, "leg 2: no spot 150 m from both players has the drill's shrimp nearest");
}

void Spot3() {
    FVector host{};
    if (!ReadPuppet() || !HostAt(host)) { HostEnds(Outcome::Invalid, "leg 3: the players could not be read"); return; }
    for (float r : {20000.f, 24000.f, 17000.f, 28000.f}) {
        for (float turn : {180.f, 150.f, 210.f, 120.f, 240.f, 90.f, 270.f}) {
            FVector p = Along(g_eye, YawOf(g_aim) + turn, r);
            if (!Ground(g_eater.Get(), p) || Dist(p, g_eye) < kFarCm || Dist(p, host) < kFarCm) continue;
            g_spot3 = p;
            HostSays(Fmt("spot3 %.0f %.0f %.0f", p.X, p.Y, p.Z));
            Step(HostStep::Base3);
            return;
        }
    }
    HostEnds(Outcome::Invalid, "leg 3: no ground behind the guest 150 m from both players");
}

void Leg3() {
    if (void* shrimp = g_shrimp.Get()) {
        float c = 0.f;
        if (!Warm(shrimp, c) || !Said("c1 seen3")) {
            if (Expired())
                HostEnds(Outcome::Invalid, Fmt("leg 3: the shrimp reads %.1f C, the guest saw it %d", c,
                                               Said("c1 seen3") ? 1 : 0));
            return;
        }
        if (!Staged(3, shrimp)) return;
        const uint64_t before = SE::Refusals(SE::Refusal::Near) + SE::Refusals(SE::Refusal::InView);
        if (!CallEat(g_eater.Get())) { HostEnds(Outcome::Invalid, "leg 3: eat could not be called"); return; }
        if (g_shrimp.Get()) {
            if (SE::Refusals(SE::Refusal::Near) + SE::Refusals(SE::Refusal::InView) > before)
                HostEnds(Outcome::Fail, "leg 3: refused for a player with none near or watching");
            else
                HostEnds(Outcome::Invalid, "leg 3: the game's own eat kept the shrimp (water or render)");
            return;
        }
    }
    ParkEater();
    const int packs = CountPacks(g_spot3) - g_base3;
    if (packs != 1) {
        HostEnds(Outcome::Fail, Fmt("leg 3: eaten, with %d more empty packs at the spot on the host", packs));
        return;
    }
    UE_LOGI("%shost: leg 3 ok: eaten, one more empty pack here", kHead);
    HostSays("ate3");
    g_watch3 = true;
    Step(HostStep::Guest3);
}

void Lay4() {
    if (!ReadPuppet()) { HostEnds(Outcome::Invalid, "leg 4: the guest's puppet is gone"); return; }
    for (float turn : {180.f, 150.f, 210.f, 120.f, 240.f}) {
        FVector p = Along(g_eye, YawOf(g_aim) + turn, kOwnCm);
        if (!Ground(g_eater.Get(), p)) continue;
        // The host's last spot inside 100 m of the guest, so the host's own timer leaves this shrimp to the guest.
        if (!Lay(4, p, Along(g_eye, YawOf(g_aim) + turn, kOwnLastCm))) return;
        HostSays(Fmt("laid4 %.0f %.0f %.0f", p.X, p.Y, p.Z));
        Step(HostStep::Guest4);
        return;
    }
    HostEnds(Outcome::Invalid, "leg 4: no ground behind the guest 110 m off");
}

// The last leg: A lies as leg 3's did, and B, in the guest's view over 100 m from A, is the nearest to A of all the
// other shrimp. Both are laid and the last spot written on A in one tick.
void LayTwice() {
    FVector host{};
    if (!ReadPuppet() || !HostAt(host)) { HostEnds(Outcome::Invalid, "leg twice: the players were not read"); return; }
    for (float r : {15500.f, 17000.f, 20000.f, 24000.f}) {
        for (float turn : {180.f, 150.f, 210.f, 120.f, 240.f, 90.f, 270.f}) {
            FVector a = Along(g_eye, YawOf(g_aim) + turn, r);
            if (!Ground(g_eater.Get(), a) || Dist(a, g_eye) < kFarCm || Dist(a, host) < kFarCm ||
                ViewDot(g_eye, g_aim, a) > kBehindDot || FlatDist(a, g_spot3) < kApartCm)
                continue;
            FVector other{};
            const float rest = At(NearestShrimp(a), other) ? Dist(other, a) : 1e30f;  // the world's nearest to A
            for (float ahead : {1000.f, 2000.f, 4000.f}) {
                const FVector b = Ahead(g_eye, g_aim, ahead);
                if (Dist(a, b) <= kGameNearCm || Dist(a, b) >= rest) continue;
                void* const first = SpawnShrimp(a);
                void* const second = SpawnShrimp(b);
                g_shrimp.Set(first);
                g_second.Set(second);
                if (!first || !second || !WriteLast(g_eater.Get(), a) || NearestShrimp(a) != first ||
                    NearestShrimp(a, first) != second) {
                    HostEnds(Outcome::Invalid, "leg twice: A and B did not lie as staged");
                    return;
                }
                UE_LOGI("%shost: leg twice laid, B %.0f cm from A and %.0f cm ahead of the guest", kHead, Dist(a, b),
                        ahead);
                Step(HostStep::Twice);
                return;
            }
        }
    }
    HostEnds(Outcome::Invalid, "leg twice: no place has B, in the guest's view, the nearest to A of all the rest");
}

// One eat of two attempts: the first takes A, the second, from A's spot, asks about B in the guest's view.
void Twice() {
    void* const a = g_shrimp.Get();
    void* const b = g_second.Get();
    float ca = 0.f, cb = 0.f;
    const bool warmA = Warm(a, ca), warmB = Warm(b, cb);
    if (!warmA || !warmB) {
        if (Expired()) HostEnds(Outcome::Invalid, Fmt("leg twice: A reads %.1f C, B %.1f C", ca, cb));
        return;
    }
    FVector atA{}, atB{}, host{};
    const FVector* const last = Field<FVector>(g_eater.Get(), L"lastloc");
    if (!ReadPuppet() || !At(a, atA) || !At(b, atB) || !last || !HostAt(host)) {
        HostEnds(Outcome::Invalid, "leg twice: the stage could not be read");
        return;
    }
    std::string why = NotAlone(a, atA, host);
    if (why.empty() && (NearestShrimp(*last) != a || NearestShrimp(*last, a) != b ||
                        ViewDot(g_eye, g_aim, atB) < kPuppetDot || Rendered(b)))
        why = "A and B no longer lie as staged";
    if (!why.empty()) { HostEnds(Outcome::Invalid, "leg twice: " + why); return; }
    const uint64_t near0 = SE::Refusals(SE::Refusal::Near), view0 = SE::Refusals(SE::Refusal::InView);
    if (!CallEatTwice(g_eater.Get())) {
        HostEnds(Outcome::Invalid, "leg twice: eat could not be called with calcRep at 0");
        return;
    }
    const unsigned long long nearMore = SE::Refusals(SE::Refusal::Near) - near0;
    const unsigned long long viewMore = SE::Refusals(SE::Refusal::InView) - view0;
    if (!g_second.Get()) {
        HostEnds(Outcome::Fail, "leg twice: B, in the guest's view, was eaten by the eat's second attempt");
    } else if (g_shrimp.Get()) {
        HostEnds(nearMore + viewMore ? Outcome::Fail : Outcome::Invalid,
                 Fmt("leg twice: A stands (near +%llu, in view +%llu)", nearMore, viewMore));
    } else if (viewMore != 1) {
        HostEnds(Outcome::Fail, Fmt("leg twice: B stands, but refused for in view %llu times, not once", viewMore));
    } else {
        HostEnds(Outcome::Pass, Fmt("near and in view kept, alone eaten with one empty pack on each side, the guest's "
                                    "own eat and a second attempt refused; world shrimp %d, then %d", g_worldShrimps,
                                    WorldShrimps() - 1));  // B still stands as this is written
    }
}

void HostTick(coop::net::Session* s) {
    if (g_host == HostStep::Done) return;
    std::string rest;
    if (Heard("c1 fail ", rest)) { HostEnds(Outcome::Fail, "guest: " + rest); return; }
    if (Heard("c1 invalid ", rest)) { HostEnds(Outcome::Invalid, "guest: " + rest); return; }
    if (g_watch3 && g_frame % kCountEvery == 0 && CountPacks(g_spot3) - g_base3 > 1) {
        HostEnds(Outcome::Fail, "two more empty packs stand at leg 3's spot on the host");
        return;
    }
    switch (g_host) {
    case HostStep::Arm: {
        FVector eye{}, aim{};
        // The bound starts when slot 1 is world-ready: how long its join takes is not the drill's to judge.
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1)) { g_stepMs = ::GetTickCount64(); return; }
        if (!Heard("c1 at ", rest) ||
            sscanf_s(rest.c_str(), "%f %f %f %f %f %f", &eye.X, &eye.Y, &eye.Z, &aim.X, &aim.Y, &aim.Z) != 6) {
            if (Expired()) HostEnds(Outcome::Invalid, "the guest never reached the bed");
            return;
        }
        if (!ReadPuppet() || FlatDist(g_eye, eye) > kPuppetCm ||
            g_aim.X * aim.X + g_aim.Y * aim.Y + g_aim.Z * aim.Z < kPuppetDot) {
            if (Expired()) HostEnds(Outcome::Invalid, "the guest's puppet never stood where the guest says it stands");
            return;
        }
        void* const eater = Eater();
        if (!eater) { HostEnds(Outcome::Invalid, "no shrimp eater stands in this world"); return; }
        g_eater.Set(eater);
        ParkEater();
        // 0, 1 and 2 go on to eat; 3 is a coin; any other never.
        const int rep = CalcRep();
        if (rep < 0 || rep > 2) { HostEnds(Outcome::Invalid, Fmt("calcRep answers %d", rep)); return; }
        g_worldShrimps = WorldShrimps();
        UE_LOGI("%shost: the guest stands at (%.0f,%.0f,%.0f); %d shrimp lie in the world", kHead, g_eye.X, g_eye.Y,
                g_eye.Z, g_worldShrimps);
        Step(HostStep::Lay1);
        return;
    }
    case HostStep::Lay1: {
        if (!ReadPuppet()) { HostEnds(Outcome::Invalid, "leg 1: the guest's puppet is gone"); return; }
        FVector spot = Along(g_eye, YawOf(g_aim) + 180.f, kBehindCm);
        spot.Z -= 100.f;
        if (Lay(1, spot, spot)) Step(HostStep::Leg1);
        return;
    }
    case HostStep::Leg1:
        JudgeKept(1, SE::Refusal::Near, HostStep::Lay2);
        return;
    case HostStep::Lay2:
        Lay2();
        return;
    case HostStep::Leg2:
        JudgeKept(2, SE::Refusal::InView, HostStep::Spot3);
        return;
    case HostStep::Spot3:
        Spot3();
        return;
    case HostStep::Base3:
        if (!Heard("c1 base3 ", rest)) {
            if (Expired()) HostEnds(Outcome::Invalid, "leg 3: the guest never counted the spot");
            return;
        }
        g_base3 = CountPacks(g_spot3);
        if (Lay(3, g_spot3, g_spot3)) Step(HostStep::Leg3);
        return;
    case HostStep::Leg3:
        Leg3();
        return;
    case HostStep::Guest3:
        if (Said("c1 ok3")) Step(HostStep::Lay4);
        else if (Expired()) HostEnds(Outcome::Invalid, "leg 3: the guest never saw its shrimp eaten");
        return;
    case HostStep::Lay4:
        Lay4();
        return;
    case HostStep::Guest4:
        if (Said("c1 ok4")) {
            if (!g_shrimp.Get()) { HostEnds(Outcome::Fail, "leg 4: the host's shrimp went"); return; }
            DropShrimp();
            ParkEater();
            Step(HostStep::LayTwice);
        } else if (Expired()) {
            HostEnds(Outcome::Invalid, "leg 4: the guest never judged it");
        }
        return;
    case HostStep::LayTwice:
        LayTwice();
        return;
    case HostStep::Twice:
        Twice();
        return;
    default:
        return;
    }
}

// ---- the guest ----

void GuestSays(const std::string& what) {
    UE_LOGI("%sguest: %s", kHead, what.c_str());
    DC::Say(std::string(kHead) + "c1 " + what);
}
void GuestEnds(const char* verdict, const std::string& why) {
    GuestSays(std::string(verdict) + " " + why);
    Step(GuestStep::Done);
}

// Where the guest stands and looks, and its eater's last spot parked on it: its own timer finds it near.
void Arrived() {
    void* const me = coop::players::Registry::Get().Local();
    FVector at{}, eye{};
    if (!At(me, at) || FlatDist(at, g_bed) > kBedOffCm) {
        GuestEnds("invalid", Fmt("the walk ended %.0f cm from the bed, state %d", FlatDist(at, g_bed),
                                 g_walk->state.load()));
        return;
    }
    void* const eater = Eater();
    if (!eater || !E::ReadMainPlayerCameraLocation(me, eye) || !WriteLast(eater, eye)) {
        GuestEnds("invalid", "no shrimp eater or no camera here");
        return;
    }
    g_eater.Set(eater);
    const ue_wrap::FRotator rot = E::GetControlRotation(E::GetController(me));
    const FVector aim = Forward(rot.Yaw, rot.Pitch);
    GuestSays(Fmt("at %.0f %.0f %.0f %.3f %.3f %.3f", eye.X, eye.Y, eye.Z, aim.X, aim.Y, aim.Z));
    Step(GuestStep::Spot3);
}

// The guest's own eat on its copy, the last spot on it: refused, or the copy goes.
void Ready4() {
    void* const copy = g_shrimp.Get();
    if (!copy) { GuestEnds("fail", "leg 4: the guest's copy of the shrimp was eaten"); return; }
    void* const eater = g_eater.Get();
    float c = 0.f;
    if (!Warm(copy, c)) {
        if (Expired()) GuestEnds("invalid", Fmt("leg 4: the copy reads %.1f C", c));
        return;
    }
    const int rep = CalcRep();
    FVector at{}, me{};
    if (!eater || rep < 0 || rep > 2 || !At(copy, at) || !At(coop::players::Registry::Get().Local(), me) ||
        Dist(at, me) < kGameNearCm || Rendered(copy)) {
        GuestEnds("invalid", Fmt("leg 4: calcRep %d, the copy %.0f cm from the guest, or rendered here", rep,
                                 Dist(at, me)));
        return;
    }
    if (!WriteLast(eater, at) || NearestShrimp(at) != copy) {
        GuestEnds("invalid", "leg 4: the copy is not the nearest to the last spot");
        return;
    }
    const uint64_t before = SE::Refusals(SE::Refusal::ClientsOwn);
    if (!CallEat(eater)) { GuestEnds("invalid", "leg 4: eat could not be called"); return; }
    if (!g_shrimp.Get()) { GuestEnds("fail", "leg 4: the guest's own eat took its copy"); return; }
    if (SE::Refusals(SE::Refusal::ClientsOwn) == before) {
        GuestEnds("fail", "leg 4: the copy stands, but the guest's eat was not refused");
        return;
    }
    WriteLast(eater, me);
    GuestSays("ok4");
    Step(GuestStep::Done);
}

void GuestTick() {
    if (g_guest == GuestStep::Done) return;
    int more = 0;
    const bool counted = g_watch3 && g_frame % kCountEvery == 0;
    if (counted) {
        more = CountPacks(g_spot3) - g_base3;
        if (more > 1) { GuestEnds("fail", "leg 3: two more empty packs stand at the spot here"); return; }
    }
    switch (g_guest) {
    case GuestStep::Arm: {
        void* const me = coop::players::Registry::Get().Local();
        if (!coop::net_pump::HasAnnouncedWorldReady() || !me) return;
        const coop::shelter_spot::Target bed = coop::shelter_spot::Choose(me);
        if (bed.kind != coop::shelter_spot::Kind::Bed) { GuestEnds("invalid", "no bed spot in this world"); return; }
        g_bed = {bed.x, bed.y, bed.z};
        g_walk = coop::director::StartBackgroundWalk(g_bed, kBedReachCm, kWalkSeconds);
        UE_LOGI("%sguest: walking to the bed", kHead);
        Step(GuestStep::Walk);
        return;
    }
    case GuestStep::Walk:
        if (g_walk && g_walk->state.load() != 0) Arrived();
        else if (Expired()) GuestEnds("invalid", "the walk to the bed never ended");
        return;
    case GuestStep::Spot3:
        if (HeardSpot("host spot3 ", g_spot3)) {
            g_base3 = CountPacks(g_spot3);
            g_watch3 = true;
            GuestSays(Fmt("base3 %d", g_base3));
            Step(GuestStep::Seen3);
        } else if (Expired()) {
            GuestEnds("invalid", "leg 3: the host never said the spot");
        }
        return;
    case GuestStep::Seen3:
        if (ShrimpAt(g_spot3)) {
            GuestSays("seen3");
            Step(GuestStep::Ate3);
        } else if (Said("host ate3")) {
            Step(GuestStep::Ate3);
        } else if (Expired()) {
            GuestEnds("invalid", "leg 3: the host's shrimp never stood here");
        }
        return;
    case GuestStep::Ate3:
        // A copy gone with no new pack is not yet a failure: the host sends the shrimp's end inside the eat and the
        // pack's birth a tick later (host_spawn_watcher queues it), so the pack is still on its way.
        if (counted && more == 1 && Said("host ate3") && !ShrimpAt(g_spot3)) {
            GuestSays("ok3");
            Step(GuestStep::Lay4);
        } else if (Expired()) {
            GuestEnds("invalid", Fmt("leg 3: the copy stands %d, %d more empty packs here", ShrimpAt(g_spot3) ? 1 : 0,
                                     CountPacks(g_spot3) - g_base3));
        }
        return;
    case GuestStep::Lay4: {
        FVector spot{};
        void* const copy = HeardSpot("host laid4 ", spot) ? ShrimpAt(spot) : nullptr;
        if (copy) {
            g_shrimp.Set(copy);
            Step(GuestStep::Ready4);
        } else if (Expired()) {
            GuestEnds("invalid", "leg 4: the host's shrimp never stood here");
        }
        return;
    }
    case GuestStep::Ready4:
        Ready4();
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (!On() || !s || !s->running() || !s->connected()) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();  // the first step's bound starts at the first connected tick
    ++g_frame;
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else GuestTick();
}

void OnDisconnect() {
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    if (g_host != HostStep::Arm && g_host != HostStep::Done) DropShrimp();  // the host's own; a guest's copy stays
    g_shrimp.Reset();
    g_second.Reset();
    g_eater.Reset();
    g_host = HostStep::Arm;
    g_guest = GuestStep::Arm;
    g_watch3 = false;
    g_stepMs = 0;
}

}  // namespace coop::dev::shrimp_eater_drill
