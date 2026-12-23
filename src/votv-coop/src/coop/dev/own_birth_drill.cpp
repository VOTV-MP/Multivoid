// coop/dev/own_birth_drill.cpp -- see coop/dev/own_birth_drill.h.

#include "coop/dev/own_birth_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/roach_sync.h"
#include "coop/dev/drill_props.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/prop_spawn_authoring.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <atomic>
#include <cmath>
#include <string>

namespace coop::dev::own_birth_drill {
namespace {

namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace PS  = harness::autotest::peer_signal;
namespace RV  = coop::rig_verdict;
namespace RS  = coop::roach_sync;
namespace DI  = coop::prop_drop_intent::dev;
namespace AU  = coop::prop_spawn_authoring::dev;

constexpr int   kStepSec = 180;         // a bound on the other peer's step or a birth: INVALID only
constexpr int   kHostRoaches = 8;       // the roaches the host adds around its player
constexpr int   kRollsPerTask = 200;    // the spawner's ticks run in one game-thread task
constexpr float kLifeSlackS = 60.f;     // the lifespan read may be this much under the game's: the time since the birth

bool  Husk() { return coop::config::ResolveEnum(coop::config_registry::rows::own_birth_drill) == "husk"; }
const char* Tag() { return Husk() ? "own-birth-husk" : "own-birth-forest"; }
float GameLife() { return Husk() ? 300.f : 600.f; }   // cockroachMaster_C's and pineconeSpawner_C's own SetLifeSpan

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("own-birth-drill: a game-thread task faulted -- what it was to read stays unread");
}

// Poll `pred` on the game thread every 100 ms for at most `seconds`; a bound passing is an INVALID verdict (named).
template <class Pred>
bool WaitGT(const char* what, int seconds, Pred pred) {
    return PS::WaitFor(what, seconds, [&] {
        bool ok = false;
        OnGT([&] { ok = pred(); });
        return ok;
    });
}

// ---- the host ----

// Roaches on the floor round the host's player, by the game's own addRoach: its next snapshot carries them to the client.
int AddRoaches() {
    int added = 0;
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return 0;
    for (int k = 0; k < kHostRoaches; ++k) {
        const float rad = static_cast<float>(k) * 0.7853982f;
        const float r = 600.f + 300.f * static_cast<float>(k % 3);
        const float x = at.X + std::cos(rad) * r, y = at.Y + std::sin(rad) * r;
        float floorZ = 0.f;
        if (!coop::dev::drill_props::FloorAt(me, x, y, at.Z + 200.f, 800.f, 20.f, &floorZ)) continue;
        if (RS::DevAddRoach(x, y, floorZ + 30.f)) ++added;
    }
    return added;
}

void RunHost() {
    if (!WaitGT("the host's world settled and the object index caught up", 360, [] {
            return coop::players::Registry::Get().Local() && coop::host_world_settle::Settled() &&
                   ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
        }))
        return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", kStepSec,
                [] { return harness::session_runtime::Session().IsSlotWorldReady(1); }))
        return;
    if (Husk()) {
        int added = 0;
        OnGT([&] { added = AddRoaches(); });
        if (added == 0) {
            RV::Say(Tag(), RV::Outcome::Invalid, "the host's addRoach added no roach round its player");
            return;
        }
        UE_LOGI("own-birth-drill: HOST %d roach(es) added round its player", added);
    }
    PS::Mark("go");

    std::string key;
    if (!PS::AwaitText("client_sent", key, 2 * kStepSec)) return;
    if (key[0] == '-') {
        UE_LOGI("own-birth-drill: HOST the client has judged");
        return;
    }
    const std::wstring wkey(key.begin(), key.end());
    std::wstring cls;
    float life = 0.f;
    bool read = false;
    if (!WaitGT("the client's prop on the host", kStepSec, [&] {
            void* const prop = coop::prop_key_index::Find(wkey);
            if (!prop) return false;
            cls = R::ClassNameOf(prop);
            read = E::TryGetActorLifeSpan(prop, life);
            return true;
        }))
        return;
    if (!read) {
        RV::Say(Tag(), RV::Outcome::Invalid, "the host's %ls '%s' gave no lifespan to read", cls.c_str(), key.c_str());
        return;
    }
    const bool ok = life > GameLife() - kLifeSlackS && life <= GameLife() + coop::net::kDropLifeUnitS;
    RV::Say(Tag(), ok ? RV::Outcome::Pass : RV::Outcome::Fail,
            "the host holds the client's %ls '%s' with %.0f s of life left (the game gives it %.0f s)", cls.c_str(), key.c_str(),
            life, GameLife());
}

// ---- the client ----

// CLIENT, game thread: one try at the birth. True once the game's own code made one (the authoring seam counted it).
bool TryBirth(unsigned before) {
    if (Husk()) return RS::DevCrushFirst() && AU::OwnEffects() != before;
    void* spawner = nullptr;
    for (void* o : R::FindObjectsByClass(L"pineconeSpawner_C"))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) { spawner = o; break; }
    void* const tick = spawner ? R::FindDispatchFunctionCached(R::ClassOf(spawner), L"ReceiveTick") : nullptr;
    for (int i = 0; tick && i < kRollsPerTask && AU::OwnEffects() == before; ++i) {
        ue_wrap::ParamFrame f(tick);
        if (!f.valid() || !f.Set<float>(L"DeltaSeconds", 0.1f) || !ue_wrap::Call(spawner, f)) return false;
    }
    return AU::OwnEffects() != before;
}

void* g_sent = nullptr;   // the last actor the drain authored an intent for (the observer below); compared, never read through
void OnAuthored(void* actor) { g_sent = actor; }

void RunClient() {
    if (!WaitGT("this client's join complete", 480, [] {
            coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
            return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
                   coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && host && host->valid();
        }))
        return;
    PS::Mark("client_ready");
    if (!PS::Await("go", kStepSec)) return;

    void* born = nullptr;
    std::string key;
    std::wstring cls;
    bool sent = false;
    // The birth, and then its drain: the birth's key and class are read while it stands, at the birth's own task.
    if (!WaitGT(Husk() ? "a roach crushed on this client" : "a forest drop by this client's own spawner", kStepSec, [&] {
            DI::SetAuthoredObserver(&OnAuthored);
            if (!TryBirth(AU::OwnEffects())) return false;
            born = AU::LastOwnEffect();
            if (!born) return false;
            cls = R::ClassNameOf(born);
            return true;
        })) {
        PS::Mark("client_sent", "-");
        return;
    }
    if (!WaitGT("the birth through this client's drain", kStepSec, [&] {
            if (DI::IsPending(born)) return false;
            sent = g_sent == born;
            if (AU::LastOwnEffect() == born)
                for (const wchar_t c : ue_wrap::prop::GetInteractableKeyString(born)) key.push_back(static_cast<char>(c));
            DI::SetAuthoredObserver(nullptr);
            return true;
        })) {
        PS::Mark("client_sent", "-");
        return;
    }
    if (!sent) {
        PS::Mark("client_sent", "-");
        RV::Say(Tag(), RV::Outcome::Fail, "this client's %ls '%s' left its queue unsent: no other peer has it", cls.c_str(),
                key.c_str());
        return;
    }
    if (key.empty()) {
        PS::Mark("client_sent", "-");
        RV::Say(Tag(), RV::Outcome::Invalid, "this client's %ls was gone before its key was read", cls.c_str());
        return;
    }
    UE_LOGI("own-birth-drill: CLIENT its %ls '%s' was sent to the host", cls.c_str(), key.c_str());
    PS::Mark("client_sent", key);
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    if (!PS::Begin(Tag())) return 0;
    if (harness::autotest::IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace coop::dev::own_birth_drill
