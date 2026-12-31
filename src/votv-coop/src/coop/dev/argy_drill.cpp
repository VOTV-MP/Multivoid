// coop/dev/argy_drill.cpp -- see coop/dev/argy_drill.h.

#include "coop/dev/argy_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"  // StartBackgroundWalk: to the middle shrimp
#include "coop/creatures/served_player.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/argy_spawner.h"
#include "coop/world/spawn_authority.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/prop_flags.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/daynightcycle.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>

namespace coop::dev::argy_drill {
namespace {

namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace DC  = coop::dev::drill_chat;
namespace DNC = ue_wrap::daynightcycle;
namespace RV  = coop::rig_verdict;

constexpr const char* kVerdict = "argy";
constexpr const char* kHead    = "[ARGY-DRILL] ";

// NewBlueprint11_C's tick: four corner shrimp within 100 of these (@4, @14), the middle one within 50 of
// argy_spawner::MiddleShrimp (@26), the player within 1000 of the middle one (@37), the hour 0 (@41).
const ue_wrap::FVector kCorners[4] = {
    {-70000.f, 70000.f, 8925.f}, {70000.f, 70000.f, 17775.f}, {70000.f, -70000.f, 7910.f}, {-70000.f, -70000.f, 16565.f}};
constexpr float    kCornerCm      = 100.f;
constexpr float    kMiddleCm      = 50.f;
constexpr float    kPlayerCm      = 1000.f;
constexpr float    kWalkReachCm   = 300.f;
constexpr int      kWalkDeadlineS = 90;
constexpr float    kFacingDeg     = 30.f;
constexpr uint64_t kStepBoundMs   = 120000;   // any step to its event; past it the run says INVALID

enum class Mode : uint8_t { Off, Run, NoRow };
Mode TheMode() {
    static const Mode m = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::argy_drill);
        return v == "run" ? Mode::Run : v == "no_row" ? Mode::NoRow : Mode::Off;
    }();
    return m;
}

enum class Step : uint8_t { Arm, Lay, Hour, Stand, Inputs, Spawned, Await, Walk, Copy, Done };
Step     g_step = Step::Arm;
uint64_t g_stepMs = 0;
uint64_t g_frame = 0;
uint64_t g_heldFrame = 0;
uint64_t g_ticks0 = 0;  // HOST: the spawner's ticks when the inputs held
int      g_argies0 = 0;
int      g_hourTries = 0;
uint64_t g_hourFrame = 0;
std::string g_lastWhyNot;
ue_wrap::CachedObjRef g_shrimp[5];  // HOST: the four corners, then the middle
ue_wrap::CachedObjRef g_copies[5];  // CLIENT: its copies of them, in the same order
std::shared_ptr<coop::director::BackgroundWalk> g_walk;

void Next(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}
bool Expired() { return ::GetTickCount64() - g_stepMs > kStepBoundMs; }

const ue_wrap::FVector& Spot(int i) { return i < 4 ? kCorners[i] : coop::argy_spawner::MiddleShrimp(); }
int Left(const ue_wrap::CachedObjRef (&shrimp)[5]) {
    int n = 0;
    for (const auto& s : shrimp)
        if (s.Get()) ++n;
    return n;
}

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}
bool At(void* a, ue_wrap::FVector& out) { return a && R::IsLive(a) && E::TryGetActorLocation(a, out); }

int LiveCount(const wchar_t* cls, void** last = nullptr) {
    int n = 0;
    for (void* o : R::FindObjectsByClass(cls)) {
        if (!o || !R::IsLive(o) || R::NameStartsWith(R::NameOf(o), L"Default__")) continue;
        ++n;
        if (last) *last = o;
    }
    return n;
}

void Cleanup() {
    for (auto& s : g_shrimp)
        if (void* a = s.Get()) E::DestroyActor(a);
}

void HostEnds(RV::Outcome o, const std::string& why) {
    UE_LOGI("%shost %s: %s", kHead, o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID",
            why.c_str());
    RV::Say(kVerdict, o, "%s", why.c_str());
    Cleanup();
    Next(Step::Done);
}

void ClientSays(const std::string& what) {
    UE_LOGI("%sclient: %s", kHead, what.c_str());
    DC::Say(std::string(kHead) + "c1 " + what);
}

// CLIENT: finds its copies of the five laid shrimp on their spots, within the script's own reach of each. False until
// all five stand.
bool FindCopies() {
    for (auto& c : g_copies) c.Reset();
    for (void* o : R::FindObjectsByClass(L"prop_food_shrimp_C")) {
        ue_wrap::FVector at{};
        if (!o || R::NameStartsWith(R::NameOf(o), L"Default__") || !At(o, at)) continue;
        for (int i = 0; i < 5; ++i)
            if (Dist(at, Spot(i)) <= (i < 4 ? kCornerCm : kMiddleCm)) g_copies[i].Set(o);
    }
    return Left(g_copies) == 5;
}

// A shrimp pinned before its init: frozen, so init() leaves it not simulating and it stays on its spot.
void Pin(void* /*ctx*/, void* actor) { ue_wrap::prop::WriteFrozen(actor, true); }

// AActor::WasRecentlyRendered(1.0), the middle shrimp's test (@29) on this machine.
bool Rendered(void* actor) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(actor), L"WasRecentlyRendered"));
    if (!f.valid() || !f.Set<float>(L"Tolerance", 1.f) || !ue_wrap::Call(actor, f)) return true;
    return f.Get<bool>(L"ReturnValue");
}

void* ClientBody() {
    coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(1);
    return (rp && rp->valid() && rp->HasPose()) ? rp->GetActor() : nullptr;
}

// Whether every input of the spawner's tick holds this frame; `why` says the first that does not.
bool InputsHold(std::string& why) {
    char b[160];
    for (int i = 0; i < 4; ++i) {
        ue_wrap::FVector p{};
        if (!At(g_shrimp[i].Get(), p) || Dist(p, kCorners[i]) > kCornerCm) {
            std::snprintf(b, sizeof(b), "corner shrimp %d gone or off its spot", i);
            why = b;
            return false;
        }
    }
    ue_wrap::FVector mid{};
    void* m = g_shrimp[4].Get();
    if (!At(m, mid) || Dist(mid, coop::argy_spawner::MiddleShrimp()) > kMiddleCm) { why = "the middle shrimp is off its spot"; return false; }
    int32_t h = -1, mi = -1, d = -1;
    if (!DNC::ReadTimeZ(h, mi, d) || h != 0) {
        std::snprintf(b, sizeof(b), "the hour is %d", static_cast<int>(h));
        why = b;
        return false;
    }
    if (Rendered(m)) { why = "the middle shrimp is rendered on the host"; return false; }
    ue_wrap::FVector c{}, me{};
    if (!At(ClientBody(), c)) { why = "the client's puppet has no pose"; return false; }
    if (!At(coop::players::Registry::Get().Local(), me)) { why = "the host has no body"; return false; }
    const float dc = Dist(c, mid), dh = Dist(me, mid);
    if (dc > kPlayerCm || dh <= kPlayerCm || dc >= dh) {
        std::snprintf(b, sizeof(b), "the client is %.0f cm from the middle shrimp, the host %.0f", dc, dh);
        why = b;
        return false;
    }
    return true;
}

// The spawner's own tick, post-hooked (a Blueprint event the engine dispatches by ProcessEvent): its body runs at the
// actor's tick rate, not every frame, so the drill judges on the first of its ticks to start after the inputs held.
UE_FACT_FN(kRowSpawnerTick, "argy_drill", L"NewBlueprint11_C", L"ReceiveTick", Declared);
uint64_t g_ticks = 0;
uint64_t g_lastTickMs = 0;
int      g_tickLines = 0;
void* g_tickFn = nullptr;
bool  g_tickHooked = false;
void OnSpawnerTickPost(void* /*context*/, void* /*source*/, void* /*result*/) {
    const uint64_t now = ::GetTickCount64();
    if (g_tickLines < 4 && g_lastTickMs) {
        ++g_tickLines;
        UE_LOGI("%shost: the spawner ticked, %llu ms after its last", kHead, static_cast<unsigned long long>(now - g_lastTickMs));
    }
    g_lastTickMs = now;
    ++g_ticks;
}
bool TickHooked() {
    if (!g_tickHooked) {
        const ue_wrap::facts::Resolved res = ue_wrap::facts::Resolve(kRowSpawnerTick);
        g_tickFn = res.Fn();
        g_tickHooked = g_tickFn && ue_wrap::ufunction_hook::InstallPostHook(res, &OnSpawnerTickPost, true);
    }
    return g_tickHooked;
}

// What each spawner's last tick found, read from its own arrays: `checks` (@15, one bool per corner overlap) and `gs`
// (@17, the corner shrimp gathered). Its tick clears and refills both, so they tell how far that tick got.
void SpawnerDiag() {
    for (void* sp : R::FindObjectsByClass(L"NewBlueprint11_C")) {
        if (!sp || !R::IsLive(sp) || R::NameStartsWith(R::NameOf(sp), L"Default__")) continue;
        ue_wrap::FVector at{};
        E::TryGetActorLocation(sp, at);
        std::string checks = "?";
        int gs = -1;
        const int32_t oc = R::FindPropertyOffset(R::ClassOf(sp), L"checks");
        const int32_t og = R::FindPropertyOffset(R::ClassOf(sp), L"gs");
        if (oc >= 0) {
            const uint8_t* base = static_cast<const uint8_t*>(sp) + oc;
            const uint8_t* data = *reinterpret_cast<const uint8_t* const*>(base);
            const int32_t num = *reinterpret_cast<const int32_t*>(base + sizeof(void*));
            checks.clear();
            for (int32_t i = 0; data && i < num && i < 8; ++i) checks += data[i] ? '1' : '0';
            if (checks.empty()) checks = "(empty)";
        }
        if (og >= 0) gs = *reinterpret_cast<const int32_t*>(static_cast<const uint8_t*>(sp) + og + sizeof(void*));
        UE_LOGI("%shost: spawner %ls at (%.0f,%.0f,%.0f) tick=%d checks=%s gs=%d served=%u", kHead,
                R::ToString(R::NameOf(sp)).c_str(), at.X, at.Y, at.Z, E::IsActorTickEnabled(sp) ? 1 : 0, checks.c_str(), gs,
                static_cast<unsigned>(coop::served_player::ServedSlot(sp)));
    }
}

float YawTo(const ue_wrap::FVector& from, const ue_wrap::FVector& to) {
    return std::atan2(to.Y - from.Y, to.X - from.X) * 180.f / 3.14159265f;
}
float YawGap(float a, float b) {
    float d = std::fmod(std::fabs(a - b), 360.f);
    return d > 180.f ? 360.f - d : d;
}

// HOST: the client's answer ends the run wherever the host stands. A fail or an invalid is the verdict at once; an ok
// passes only when the host reads the same on its side, one argy more and no laid shrimp.
bool ClientDone() {
    std::string rest;
    if (g_step == Step::Arm || !DC::SeenRestOf(std::string(kHead) + "c1 done ", &rest)) return false;
    if (rest.rfind("ok", 0) != 0) {
        HostEnds(rest.rfind("fail", 0) == 0 ? RV::Outcome::Fail : RV::Outcome::Invalid, "client: " + rest);
        return true;
    }
    const int argies = LiveCount(L"prop_argy_C") - g_argies0, left = Left(g_shrimp);
    if (argies == 1 && left == 0)
        HostEnds(RV::Outcome::Pass, "client: " + rest);
    else
        HostEnds(RV::Outcome::Fail, "the host holds " + std::to_string(argies) + " argy more and " +
                                        std::to_string(left) + " laid shrimp");
    return true;
}

void HostTick(coop::net::Session* s) {
    ++g_frame;
    if (ClientDone()) return;
    switch (g_step) {
    case Step::Arm:
        if (!coop::host_world_settle::Settled() || !s->IsSlotWorldReady(1) ||
            !DC::SeenHas(std::string(kHead) + "c1 ready")) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "the client never got ready");
            return;
        }
        if (LiveCount(L"NewBlueprint11_C") == 0) { HostEnds(RV::Outcome::Invalid, "this world has no argy spawner"); return; }
        if (!TickHooked()) { HostEnds(RV::Outcome::Invalid, "the spawner's tick could not be hooked"); return; }
        Next(Step::Lay);
        return;
    case Step::Lay:
        for (int i = 0; i < 5; ++i) {
            void* a = ue_wrap::item_spawn::Spawn(L"prop_food_shrimp_C", Spot(i), &Pin, nullptr);
            if (!a) { HostEnds(RV::Outcome::Invalid, "a shrimp did not spawn"); return; }
            g_shrimp[i].Set(a);
        }
        UE_LOGI("%shost: five shrimp laid and pinned", kHead);
        g_hourTries = 0;
        g_hourFrame = 0;
        Next(Step::Hour);
        return;
    case Step::Hour: {
        // The cycle rebuilds timeZ from `day` each tick: write `day`, read the hour a few frames on.
        if (g_hourFrame && g_frame < g_hourFrame + 3) return;
        int32_t h = -1, mi = -1, d = -1;
        float total = 0.f, day = 0.f, scale = 0.f, maxT = 0.f;
        if (!DNC::ReadTimeZ(h, mi, d) || !DNC::ReadClock(total, day, scale) || !DNC::ReadMaxTime(maxT) || maxT <= 0.f) {
            if (Expired()) HostEnds(RV::Outcome::Invalid, "the clock never resolved");
            return;
        }
        if (h == 0) {
            UE_LOGI("%shost: the hour is 0 (minute %d)", kHead, static_cast<int>(mi));
            DC::Say(std::string(kHead) + "host laid");
            Next(Step::Stand);
            return;
        }
        if (++g_hourTries > 3) { HostEnds(RV::Outcome::Invalid, "the hour would not go to 0"); return; }
        const float minutes = static_cast<float>((24 - h) * 60 - mi + 2);
        float to = day + minutes * maxT / 1440.f;
        while (to >= maxT) to -= maxT;
        DNC::ApplyClock(total, to);
        g_hourFrame = g_frame;
        UE_LOGI("%shost: the hour was %d:%02d, day %.1f of %.1f -> %.1f", kHead, static_cast<int>(h), static_cast<int>(mi),
                day, maxT, to);
        return;
    }
    case Step::Stand:
        if (DC::SeenHas(std::string(kHead) + "c1 at")) {
            g_lastWhyNot.clear();
            Next(Step::Inputs);
        } else if (Expired()) {
            HostEnds(RV::Outcome::Invalid, "the client never reached the ritual");
        }
        return;
    case Step::Inputs: {
        std::string why;
        if (!InputsHold(why)) {
            if (why != g_lastWhyNot) {
                UE_LOGI("%shost: not yet: %s", kHead, why.c_str());
                g_lastWhyNot = why;
            }
            if (Expired()) HostEnds(RV::Outcome::Invalid, "the spawner's inputs never all held: " + why);
            return;
        }
        g_argies0 = LiveCount(L"prop_argy_C");
        g_ticks0 = g_ticks;
        g_tickLines = 0;
        g_heldFrame = g_frame;
        UE_LOGI("%shost: every input of the spawner's tick holds (frame %llu, %d argy before)", kHead,
                static_cast<unsigned long long>(g_frame), g_argies0);
        g_step = Step::Spawned;  // the bound runs on from the first look at the inputs, however often they flip
        return;
    }
    case Step::Spawned: {
        void* argy = nullptr;
        const int n = LiveCount(L"prop_argy_C", &argy);
        if (n <= g_argies0) {
            if (Expired()) { HostEnds(RV::Outcome::Invalid, "the spawner never ticked after its inputs held"); return; }
            // The tick under way when the inputs held may have read them before: the second one after is the first
            // to start with them all in place, and its body is synchronous, so its effect is read now.
            if (g_ticks >= g_ticks0 + 2) {
                std::string why;
                if (!InputsHold(why)) {
                    UE_LOGI("%shost: an input fell away before the spawner ticked: %s", kHead, why.c_str());
                    g_step = Step::Inputs;
                    return;
                }
                SpawnerDiag();
                UE_LOGI("%shost: the middle shrimp rendered=%d now", kHead, Rendered(g_shrimp[4].Get()) ? 1 : 0);
                HostEnds(RV::Outcome::Fail, "every input of the spawner's tick held and it spawned no argy (it read the host)");
            }
            return;
        }
        // The spawner's tick spawns and destroys in one body, so with its argy seen its destroys are done.
        if (n - g_argies0 > 1) { HostEnds(RV::Outcome::Fail, "two argies stand on the host"); return; }
        if (const int left = Left(g_shrimp)) {
            HostEnds(RV::Outcome::Fail, "the argy stands and " + std::to_string(left) + " laid shrimp with it");
            return;
        }
        ue_wrap::FVector a{}, c{}, me{};
        ue_wrap::FRotator rot{};
        if (!At(argy, a) || !E::TryGetActorRotation(argy, rot) || !At(ClientBody(), c) ||
            !At(coop::players::Registry::Get().Local(), me)) {
            HostEnds(RV::Outcome::Invalid, "the argy or a player could not be read");
            return;
        }
        const float toClient = YawGap(rot.Yaw, YawTo(a, c) + 90.f), toHost = YawGap(rot.Yaw, YawTo(a, me) + 90.f);
        char b[160];
        std::snprintf(b, sizeof(b), "argy yaw %.0f: %.0f deg off the client's look, %.0f off the host's", rot.Yaw, toClient,
                      toHost);
        UE_LOGI("%shost: %s", kHead, b);
        if (toClient > kFacingDeg || toClient >= toHost) { HostEnds(RV::Outcome::Fail, std::string("the argy faces the host: ") + b); return; }
        DC::Say(std::string(kHead) + "host argy");
        Next(Step::Await);
        return;
    }
    case Step::Await:  // ClientDone, above, ends it
        if (LiveCount(L"prop_argy_C") - g_argies0 > 1)
            HostEnds(RV::Outcome::Fail, "two argies stand on the host");
        else if (Expired())
            HostEnds(RV::Outcome::Invalid, "the client never reported its copy");
        return;
    default:
        return;
    }
}

void ClientTick() {
    // From the walk on, a second argy is the failure whenever it comes.
    if ((g_step == Step::Walk || g_step == Step::Copy) && LiveCount(L"prop_argy_C") - g_argies0 > 1) {
        ClientSays("done fail two argies stand here");
        Next(Step::Done);
        return;
    }
    switch (g_step) {
    case Step::Arm:
        if (!coop::net_pump::HasAnnouncedWorldReady()) return;
        ClientSays("ready");
        Next(Step::Stand);
        return;
    case Step::Stand:
        if (DC::SeenHas(std::string(kHead) + "host laid") && FindCopies()) {
            g_argies0 = LiveCount(L"prop_argy_C");
            g_walk = coop::director::StartBackgroundWalk(coop::argy_spawner::MiddleShrimp(), kWalkReachCm, kWalkDeadlineS);
            UE_LOGI("%sclient: walking to the middle shrimp", kHead);
            Next(Step::Walk);
        } else if (Expired()) {
            ClientSays("done invalid the five laid shrimp never stood here, " + std::to_string(Left(g_copies)) +
                       " did");
            Next(Step::Done);
        }
        return;
    case Step::Walk: {
        if (!g_walk || g_walk->state.load() == 0) return;
        ue_wrap::FVector me{};
        At(coop::players::Registry::Get().Local(), me);
        const float d = Dist(me, coop::argy_spawner::MiddleShrimp());
        char b[160];
        std::snprintf(b, sizeof(b), "at (%.0f,%.0f,%.0f), %.0f cm from the middle shrimp, walk state %d", me.X, me.Y, me.Z, d,
                      g_walk->state.load());
        if (d > kPlayerCm - 100.f) {
            ClientSays(std::string("done invalid the walk ended ") + b);
            Next(Step::Done);
            return;
        }
        ClientSays(b);
        Next(Step::Copy);
        return;
    }
    case Step::Copy:
        if (!DC::SeenHas(std::string(kHead) + "host argy")) {
            if (Expired()) { ClientSays("done invalid the host never said its argy"); Next(Step::Done); }
            return;
        }
        if (const int argies = LiveCount(L"prop_argy_C") - g_argies0, left = Left(g_copies); argies == 1 && !left) {
            // The client's own spawner ticks must have been refused (coop/world/spawn_authority's row).
            const unsigned long long refused = coop::spawn_authority::RefusalCount("argySpawner.ReceiveTick");
            ClientSays(refused ? "done ok one argy and no laid shrimp, its own spawner ticks refused " +
                                     std::to_string(refused)
                               : std::string("done fail its copy stands, but its own spawner ticks were not refused"));
            Next(Step::Done);
        } else if (Expired()) {
            ClientSays("done invalid " + std::to_string(argies) + " argy came and " + std::to_string(left) +
                       " laid shrimp stayed");
            Next(Step::Done);
        }
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* s) {
    if (TheMode() == Mode::Off || !s || !s->running() || !s->connected()) return;
    if (g_step == Step::Done) return;
    if (!g_stepMs) g_stepMs = ::GetTickCount64();  // the first step's bound starts at the first connected tick
    if (s->role() == coop::net::Role::Host) HostTick(s);
    else ClientTick();
}

void OnDisconnect() {
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    if (g_step != Step::Done) Cleanup();
    for (auto& sh : g_shrimp) sh.Reset();
    for (auto& copy : g_copies) copy.Reset();
    g_step = Step::Arm;
    g_stepMs = 0;
    g_argies0 = 0;
}

}  // namespace coop::dev::argy_drill
