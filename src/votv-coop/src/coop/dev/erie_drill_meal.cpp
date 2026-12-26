// coop/dev/erie_drill_meal.cpp -- the Erie drill's arms that judge a meal of the host's Erie as a guest sees it: eat-seen
// and join-eating. See coop/dev/erie_drill.h.
//
// eat-seen: the host feeds its own Erie its cheese with the client's copy bound, and the client judges at the end of the
// eat montage on its copy: it played, the food stood in its hand while it ran, and the happy effect stood on spawnEmote.
// A host whose own meal is over with no montage on the copy is a FAIL.
// join-eating: the host feeds as the joiner's save is cut, so the save is from before the meal, and slows its own montage
// so the meal lasts until the joiner is whole (a meal is shorter than a load). The client judges once the host, told that
// the copy is bound, says that its Erie still eats and where in the montage: the copy plays it there, not from the start
// of its section, with the food in its hand.

#include "erie_drill_detail.h"

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/engine_attach.h"      // OwnPrimitiveComponents
#include "ue_wrap/engine/engine_component.h"   // ReadComponentVisible, ReadStaticMesh

#include <string>
#include <vector>

namespace coop::dev::erie_drill::detail {

namespace CP = ue_wrap::creature_presenter;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;

namespace {

constexpr float kSlowRate = 0.02f;   // a montage this slow outlasts a joiner's load
constexpr float kFarS = 0.3f;        // the host's meal is this far from where it began before a joiner's copy is judged
constexpr float kNearS = 0.1f;       // a copy eats where the host's does: a few seconds' word is a few hundredths at that rate
constexpr const wchar_t* kEat = L"eat";
constexpr const wchar_t* kHappy = L"eff_erieEmoteHappy";

// The happy effect's emitter attached to `erie`'s spawnEmote.
bool HappyStands(void* erie) {
    static std::vector<void*> components;
    E::OwnWalkStop stop;
    if (E::OwnPrimitiveComponents(erie, components, stop) <= 0) return false;
    void* const emote = ObjectOf(erie, L"spawnEmote");
    for (void* component : components) {
        if (!CP::IsParticleComponent(component) || ObjectOf(component, L"AttachParent") != emote) continue;
        void* const effect = CP::ParticleTemplate(component);
        if (effect && R::ToString(R::NameOf(effect)) == kHappy) return true;
    }
    return false;
}

// Slows the montage the host's Erie plays; false when it plays none or the call did not run.
bool SlowMeal(void* erie) {
    CP::PlayingMontage m{};
    void* const mesh = ObjectOf(erie, L"Mesh");
    void* const anim = ObjectOf(erie, L"anim");
    if (!mesh || !anim || !CP::ActiveMontage(mesh, m)) return false;
    ue_wrap::ParamFrame pf(R::FindDispatchFunctionCached(R::ClassOf(anim), L"Montage_SetPlayRate"));
    return pf.valid() && pf.Set<void*>(L"Montage", m.montage) && pf.Set<float>(L"NewPlayRate", kSlowRate) &&
           ue_wrap::Call(anim, pf);
}

// Where the montage `erie` plays stands, its own seconds; -1 when it plays none.
float MealAt(void* erie) {
    CP::PlayingMontage m{};
    void* const mesh = ObjectOf(erie, L"Mesh");
    return mesh && CP::ActiveMontage(mesh, m) ? m.position : -1.f;
}

bool Joins() { return CurrentArm() == Arm::JoinEating; }

// ---- the host's half ----

enum class HS { Start, WaitNamed, WaitCut, WaitWhole, WaitReady, WaitIdle, WaitVerdict };
HS g_h = HS::Start;
Wait g_hostWait;
uint32_t g_hostEid = 0;
float g_fedAt = 0.f;   // join-eating: where the host's montage stood as it was slowed

void HostGo(HS s) {
    g_h = s;
    g_hostWait.Start();
}

// The host's own Erie fed its cheese, eating when this returns.
bool Feed(void* erie) {
    bool eaten = false;
    if (const char* const why = HostFeeds(erie, eaten)) {
        Invalid("%s", why);
        return false;
    }
    if (!eaten || !Eating(erie)) {
        Invalid("the host's Erie is not eating after the host's feed");
        return false;
    }
    return true;
}

// ---- the client's half ----

enum class CSt { WaitReady, WaitWord, WaitMeal, WaitGo, Done };
CSt g_c = CSt::WaitReady;
Wait g_clientWait;
uint32_t g_eid = 0;
Meal g_meal;

void ClientGo(CSt s) {
    g_c = s;
    g_clientWait.Start();
}

// eat-seen: the copy's meal as it runs, judged when its montage ends.
void WatchMeal(void* erie) {
    g_meal.Sample(erie);
    if (g_meal.played && !g_meal.playing) {
        g_c = CSt::Done;
        if (!g_meal.food) return Fail("the copy ate with no food in its hand");
        if (!g_meal.effect) return Fail("no happy effect stood on the copy's spawnEmote while it ate");
        return Pass("the copy played the meal: the montage, the food in its hand, the happy effect");
    }
    if (Heard(kAgain) && !g_meal.played) return Fail("the copy never played the meal the host's Erie finished");
    g_clientWait.Late(Heard(kActed) ? "the copy's meal never ended" : "no meal came: the host never fed its Erie",
                      kBoundMs * 2);
}

// join-eating: the copy as it stands once the host says its Erie still eats.
void JudgeJoined(void* erie) {
    g_meal.Sample(erie);
    g_c = CSt::Done;
    if (!g_meal.played || !g_meal.playing) return Fail("the joiner's copy plays no meal while the host's Erie eats");
    if (!g_meal.food) return Fail("the joiner's copy eats with no food in its hand");
    uint32_t host = 0;
    if (!DataWord(1, host)) return Invalid("the host never said where its meal stands");
    const float hostAt = static_cast<float>(host) / 1000.f;
    if (std::fabs(g_meal.at - hostAt) > kNearS)
        return Fail("the joiner's copy eats at %.2f s of the montage, the host's Erie at %.2f", g_meal.at, hostAt);
    Fact("the copy eats at %.2f s of the montage, the host's Erie at %.2f", g_meal.at, hostAt);
    Pass("the joiner's copy eats from the middle of its meal with the food in its hand");
}

}  // namespace

void Meal::Sample(void* erie) {
    CP::PlayingMontage m{};
    void* const mesh = ObjectOf(erie, L"Mesh");
    playing = mesh && CP::ActiveMontage(mesh, m);
    at = playing ? m.position : 0.f;
    if (playing && R::ToString(m.section) == kEat) played = true;
    if (playing && played && !food) {
        void* const cube = ObjectOf(erie, L"cheesecube");
        void* shown = nullptr;
        bool visible = false;
        food = cube && E::ReadComponentVisible(cube, visible) && visible && E::ReadStaticMesh(cube, shown) && shown;
    }
    if (!effect) effect = HappyStands(erie);
}

void MealHostTick(coop::net::Session& s) {
    switch (g_h) {
    case HS::Start:
        if (!coop::players::Registry::Get().Local() || !coop::host_world_settle::Settled()) return;
        if (!Joins() && !HostMayStart(s)) return;
        if (CountLiving().all > 0) return Invalid("the host's world already holds an Erie");
        if (!LayProp(L"prop_erieHold_C")) return Invalid("the Erie hold did not spawn");
        HostGo(HS::WaitNamed);
        return;
    case HS::WaitNamed: {
        const Counted n = CountLiving();
        if (!n.eid) {
            g_hostWait.Late("nothing with an element id stood where it was laid");
            return;
        }
        g_hostEid = n.eid;
        Fact("it stands as eid %u", g_hostEid);
        if (Joins()) return HostGo(HS::WaitCut);
        Say(s, kData | g_hostEid);
        return HostGo(HS::WaitReady);
    }
    case HS::WaitCut: {
        if (!Captured()) {
            g_hostWait.Late("the joiner's save was never cut", kBoundMs * 4);
            return;
        }
        void* const erie = MirrorOf(g_hostEid, kErieType);
        if (!erie) return Invalid("the host's Erie is gone before the drill fed it");
        if (!Feed(erie)) return;
        if (!SlowMeal(erie)) return Invalid("the host's eat montage could not be slowed");
        g_fedAt = MealAt(erie);
        Fact("the joiner's save is cut; the host's Erie eats, its montage slowed to %.2f", kSlowRate);
        return HostGo(HS::WaitWhole);
    }
    case HS::WaitWhole:
        if (!HostMayStart(s)) {
            g_hostWait.Late("the client's world never became whole", kBoundMs * 4);
            return;
        }
        Say(s, kData | g_hostEid);
        return HostGo(HS::WaitReady);
    case HS::WaitReady: {
        if (!Heard(kReady)) {
            g_hostWait.Late("the client never bound its copy", kBoundMs * 2);
            return;
        }
        void* const erie = MirrorOf(g_hostEid, kErieType);
        if (!erie) return Invalid("the host's Erie is gone before its meal could be judged");
        if (Joins()) {
            const float at = MealAt(erie);
            if (!Eating(erie) || at < 0.f) return Invalid("the meal ended before the joiner was whole");
            if (at - g_fedAt < kFarS) return Invalid("the host's meal moved %.2f s only: its middle is its start", at - g_fedAt);
            Fact("the host's Erie still eats, at %.2f s, fed at %.2f s", at, g_fedAt);
            Say(s, kData | static_cast<uint32_t>(std::lround(at * 1000.f)));
            Say(s, kGo);
            return HostGo(HS::WaitVerdict);
        }
        if (!Feed(erie)) return;
        Say(s, kActed);
        Fact("the host's Erie eats");
        return HostGo(HS::WaitIdle);
    }
    case HS::WaitIdle: {
        void* const erie = MirrorOf(g_hostEid, kErieType);
        if (!erie) return Invalid("the host's Erie is gone during its meal");
        if (Eating(erie)) {
            g_hostWait.Late("the host's Erie never finished eating");
            return;
        }
        Say(s, kAgain);
        Fact("the host's Erie is done eating");
        return HostGo(HS::WaitVerdict);
    }
    case HS::WaitVerdict:
        g_hostWait.Late("the client never said its verdict", kBoundMs * 2);
        return;
    }
}

void MealClientTick(coop::net::Session& s) {
    switch (g_c) {
    case CSt::WaitReady:
        if (!ClientMayStart()) return;
        Fact("in the host's world");
        return ClientGo(CSt::WaitWord);
    case CSt::WaitWord:
        g_eid = NamedEid();
        if (!g_eid || !MirrorOf(g_eid, kErieType)) {
            g_clientWait.Late("the host's Erie never stood here as a mirror", kBoundMs * 4);
            return;
        }
        Say(s, kReady);
        return ClientGo(Joins() ? CSt::WaitGo : CSt::WaitMeal);
    case CSt::WaitMeal: {
        void* const erie = MirrorOf(g_eid, kErieType);
        if (!erie) return Invalid("the mirrored Erie left this client's world during the meal");
        return WatchMeal(erie);
    }
    case CSt::WaitGo: {
        if (!Heard(kGo)) {
            g_clientWait.Late("the host never said that its Erie still eats", kBoundMs * 2);
            return;
        }
        void* const erie = MirrorOf(g_eid, kErieType);
        if (!erie) return Invalid("the mirrored Erie left this client's world before it was judged");
        return JudgeJoined(erie);
    }
    case CSt::Done:
        return;
    }
}

}  // namespace coop::dev::erie_drill::detail
