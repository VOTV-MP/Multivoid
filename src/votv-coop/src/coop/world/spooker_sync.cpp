// coop/world/spooker_sync.cpp -- see coop/world/spooker_sync.h.

#include "coop/world/spooker_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the own-roll red of the push
#include "coop/creatures/served_player.h"
#include "coop/net/session.h"
#include "coop/player/guest_view.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_drive_host.h"
#include "coop/world/storm_target.h"  // PickSlot: one roll, one player
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>

namespace coop::spooker_sync {
namespace {

namespace E   = ue_wrap::engine;
namespace PDH = coop::prop_drive_host;
namespace R   = ue_wrap::reflection;
namespace sg  = ue_wrap::script_gate;
namespace UH  = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowLaunch, "spooker_sync", L"spooker_C", L"launch", Declared);
UE_FACT_FN(kRowImpulse, "spooker_sync", L"PrimitiveComponent", L"AddImpulseAtLocation", Declared);
constexpr int kLaunchTag = 0x53504b52;  // 'SPKR'

std::atomic<coop::net::Session*> g_session{nullptr};

// Game thread, but for the session pointer.
bool                  g_gateAsked = false;
void*                 g_impulseFn = nullptr;  // the native, once its pre hook is installed
bool                  g_impulseRefused = false;  // a refused install stands for the process
bool                  g_armed = false;
bool                  g_unarmedSaid = false;
void*                 g_launchFn = nullptr;   // the roll's function, as its PRE last saw it
ue_wrap::CachedObjRef g_served;               // the spooker recorded for the running roll
float                 g_keptVel = 0.f;        // its `vel`, put back when the roll ends
int                   g_forced = -1;          // a drill's slot for the next roll
uint8_t               g_slot = coop::players::kPeerIdHost;  // the last roll's
ue_wrap::CachedObjRef g_prop;                 // and the prop it came to push
Push                  g_push = Push::None;
std::optional<ue_wrap::FVector> g_from;       // where that prop stood as the push came
R::InstanceOffset     g_vel(L"vel");

// [dev] The own-roll drill's red arms. shove: a push is let through and not handed to the drive stream. seen: a push at a
// prop the picked guest looks toward is let through.
bool RedArm(const char* arm) {
    static const std::string s = coop::config::ResolveEnum(::coop::config_registry::rows::own_roll_red);
    return s == arm;
}

// The spooker's `vel`, the smoothed speed of player 0 its tick keeps; null when the member does not resolve.
float* VelOf(void* spooker) {
    const int32_t off = g_vel.Of(spooker);
    return off >= 0 ? reinterpret_cast<float*>(static_cast<uint8_t*>(spooker) + off) : nullptr;
}

// The impulse of `launch`, before it moves the prop. A push is let through only for a prop the host then streams: one not
// streamed would stand in two places.
sg::Verdict OnImpulsePre(void* context, void* /*sourceObject*/, const uint8_t* /*parms*/) {
    if (UH::CurrentCallerFrame().function != g_launchFn) return sg::Verdict::Run;
    void* const prop = R::OuterOf(context);  // the pushed root component's actor
    g_prop.Set(prop);
    sg::Verdict verdict = sg::Verdict::Cancel;
    g_from.reset();
    if (ue_wrap::FVector at{}; E::TryGetActorLocation(prop, at)) g_from = at;
    if (!RedArm("seen") && g_slot != coop::players::kPeerIdHost && g_from &&
        coop::guest_view::SlotLooksToward(g_slot, *g_from, kLaunchRadiusCm)) {
        g_push = Push::InView;
    } else if (!RedArm("shove") &&
               (PDH::CoastCapReached(prop, "spooker") || !PDH::Coast(prop, "spooker", PDH::CoastCause::Verb))) {
        g_push = Push::NotStreamed;
    } else {
        g_push = Push::Flew;
        verdict = sg::Verdict::Run;
    }
    UE_LOGI("spooker_sync: slot %u's roll came to push prop %p -- %s", static_cast<unsigned>(g_slot), prop,
            g_push == Push::Flew ? "it flies" : g_push == Push::InView ? "the guest looks toward it" : "it cannot be streamed");
    return verdict;
}

// The impulse's pre hook, installed at the first roll with a guest in and armed for one roll. False when it does not arm:
// no push of the roll could be judged or streamed.
bool ArmImpulse() {
    if (g_impulseRefused) return false;
    if (!g_impulseFn) {
        const ue_wrap::facts::Resolved impulse = ue_wrap::facts::Resolve(kRowImpulse);
        if (!impulse || !UH::InstallPreHook(impulse, &OnImpulsePre, /*armed=*/false)) {
            g_impulseRefused = true;
            return false;
        }
        g_impulseFn = impulse.Fn();
    }
    g_armed = UH::SetArmed(g_impulseFn, &OnImpulsePre, true);
    return g_armed;
}

void EndRoll() {
    if (g_armed) {
        UH::SetArmed(g_impulseFn, &OnImpulsePre, false);
        g_armed = false;
    }
    if (void* const spooker = g_served.Get()) {
        coop::served_player::Unserve(spooker);
        if (float* const vel = VelOf(spooker)) *vel = g_keptVel;
    }
    g_served.Reset();
}

sg::Verdict OnLaunchPre(const sg::Call& call) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || s->role() != coop::net::Role::Host) return sg::Verdict::Run;
    EndRoll();  // a roll whose POST never came
    const int forced = g_forced;
    g_forced = -1;
    if (!s->connected()) return sg::Verdict::Run;  // no guest in: the game's own roll
    const std::optional<uint8_t> picked = forced >= 0 ? static_cast<uint8_t>(forced) : coop::storm_target::PickSlot(*s);
    g_slot = coop::players::kPeerIdHost;
    g_prop.Reset();
    g_push = Push::None;
    g_from.reset();
    if (!picked) return sg::Verdict::Cancel;  // no player is in the world
    g_launchFn = call.function;
    if (!ArmImpulse()) {
        if (!g_unarmedSaid) {
            g_unarmedSaid = true;
            UE_LOGE("spooker_sync: the impulse's pre hook did not arm -- no prop flies while a guest is in");
        }
        return sg::Verdict::Cancel;
    }
    if (*picked == coop::players::kPeerIdHost) return sg::Verdict::Run;
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(*picked);
    if (rp && rp->valid() && rp->HasPose() &&
        coop::served_player::Serve(call.object, *picked, coop::served_player::kPlayerCamera)) {
        g_slot = *picked;
        g_served.Set(call.object);
        if (float* const vel = VelOf(call.object)) {
            g_keptVel = *vel;
            const ue_wrap::FVector v = E::GetActorVelocity(rp->GetActor());  // its movement's velocity
            *vel = std::hypot(v.X, v.Y, v.Z);
        }
    }
    return sg::Verdict::Run;  // unserved, the roll is the host's own
}

void OnLaunchPost(const sg::Call& /*call*/) { EndRoll(); }

}  // namespace

Roll DevLastRoll() { return {g_slot, g_prop.Get(), g_push, g_from}; }

void DevForceNextPick(uint8_t slot) { g_forced = slot; }

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_gateAsked) return;
    g_gateAsked = true;
    if (!sg::WatchName(kRowLaunch, kLaunchTag, &OnLaunchPre, &OnLaunchPost))
        UE_LOGE("spooker_sync: the script gate refused the watch on spooker_C.launch -- every roll of the host's is "
                "around its own player, and what it pushes crosses to nobody");
}

void OnDisconnect() {
    EndRoll();
    g_launchFn = nullptr;
    g_forced = -1;
    g_slot = coop::players::kPeerIdHost;
    g_prop.Reset();
    g_push = Push::None;
    g_from.reset();
    g_session.store(nullptr, std::memory_order_release);
}

}  // namespace coop::spooker_sync
