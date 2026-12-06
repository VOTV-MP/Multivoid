// coop/world/bury/bury_throw_client.cpp -- see coop/world/bury/bury_throw_client.h.

#include "coop/world/bury/bury_throw_client.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld
#include "coop/world/bury/bury_dig_client.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/shovel_dirt.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace coop::bury_throw_client {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;
namespace SD = ue_wrap::shovel_dirt;

// The game's own throw of a shovel's dirt (mainPlayer.cpp:17024): a Blueprint body that spawns the ball, called from the dig montage's
// notify (:2380) and followed by the caller's own emptying of the shovel component (:2385).
UE_FACT_FN(kRowThrow, "bury", L"mainPlayer_C", L"throwShovelItem", Declared);
constexpr int kTagThrow = 0x42525448;   // 'BRTH'

constexpr size_t kPendingMax = 8;       // the asks whose answer may still come

std::atomic<N::Session*> g_session{nullptr};
enum class Reg : uint8_t { Pending, Registered, Refused };
Reg g_reg = Reg::Pending;
bool g_liveSaid = false;
R::ParamOffset g_velOff{L"NewVel"};
uint32_t g_pending[kPendingMax] = {};
size_t g_pendingAt = 0;
uint32_t g_taken = 0, g_asked = 0, g_linkRefused = 0, g_unread = 0, g_redHeld = 0, g_answered = 0;
bool g_unreadSaid = false;
ThrowHook g_throwHook = nullptr;
AnswerHook g_answerHook = nullptr;

// The dev row of the bury drill's shovel_fill arm: a throw asks the host for nothing (the game's own call is still cancelled), resolved once.
bool ThrowAskOff() {
    static const bool s = ::coop::config::ResolveFlag(::coop::config_registry::rows::bury_throw_ask_off);
    return s;
}

bool OnClient() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == N::Role::Client;
}

// One throw sent: the request id, or 0 when the link refused it.
uint32_t Send(const SD::Load& load, const float (&vel)[3]) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    N::BuryThrowAskPayload p{};
    p.op = N::bury_ask_op::kThrow;
    p.requestId = coop::bury_dig_client::NextRequestId();
    p.place[0] = load.place.X;
    p.place[1] = load.place.Y;
    p.place[2] = load.place.Z;
    p.rot[0] = load.rot.Pitch;
    p.rot[1] = load.rot.Yaw;
    p.rot[2] = load.rot.Roll;
    for (int i = 0; i < 3; ++i) p.vel[i] = vel[i];
    const bool sent = s && s->connected() && s->SendReliableToSlot(0, N::ReliableKind::BuryAsk, &p, sizeof(p));
    ++g_asked;
    if (!sent) {
        ++g_linkRefused;
        return 0;
    }
    g_pending[g_pendingAt++ % kPendingMax] = p.requestId;
    UE_LOGI("bury: this client's shovel throw, from %.0f %.0f %.0f at %.0f cm/s, is asked of the host as request %u", static_cast<double>(p.place[0]),
            static_cast<double>(p.place[1]), static_cast<double>(p.place[2]),
            std::sqrt(static_cast<double>(vel[0]) * vel[0] + static_cast<double>(vel[1]) * vel[1] + static_cast<double>(vel[2]) * vel[2]),
            p.requestId);
    return p.requestId;
}

// The local player's throwShovelItem on a client whose world is announced, with dirt on its shovel: cancelled, and asked of the host. The
// body's other caller never exists (the notify of the dig montage is the only one), but a call on any other player's pawn is not ours to
// cancel. A shovel with no dirt runs the body, which does nothing.
sg::Verdict OnThrowPre(const sg::Call& call) {
    if (!OnClient() || !call.object || !coop::net_pump::IsInAnnouncedWorld(call.object)) return sg::Verdict::Run;
    if (call.object != coop::players::Registry::Get().Local()) return sg::Verdict::Run;
    SD::Load load;
    const SD::State state = SD::Read(call.object, load);
    if (state == SD::State::Empty) return sg::Verdict::Run;
    ++g_taken;
    const int32_t velAt = g_velOff.Of(call.function);
    float vel[3] = {};
    if (state == SD::State::Unread || velAt < 0 || !call.locals) {
        // The ball cannot be described to the host, and a ball the game made here would be one the host never saw: the call is cancelled
        // all the same, and the throw is lost, said once.
        ++g_unread;
        if (!g_unreadSaid) {
            g_unreadSaid = true;
            UE_LOGW("bury: this client's shovel throw did not read (its shovel component, its transform or NewVel) -- the throw is cancelled and "
                    "not asked of the host (counted, said once)");
        }
        if (g_throwHook) {
            const float none[3] = {};
            g_throwHook(0, none, none);
        }
        return sg::Verdict::Cancel;
    }
    std::memcpy(vel, call.locals + velAt, sizeof(vel));
    uint32_t id = 0;
    if (ThrowAskOff()) ++g_redHeld;
    else id = Send(load, vel);
    if (g_throwHook) {
        const float place[3] = {load.place.X, load.place.Y, load.place.Z};
        g_throwHook(id, place, vel);
    }
    return sg::Verdict::Cancel;
}

void RegisterWatch() {
    if (g_reg != Reg::Pending) return;
    if (sg::WatchName(kRowThrow, kTagThrow, &OnThrowPre, nullptr)) {
        g_reg = Reg::Registered;
        return;
    }
    g_reg = Reg::Refused;
    UE_LOGE("bury: the script-body gate refused the watch on '%ls' of '%ls' -- for the rest of this process a client's shovel throws its own dirt",
            kRowThrow.Name(), kRowThrow.Class());
}

void RetireWatch() {
    if (g_reg != Reg::Registered) return;
    sg::UnwatchName(kRowThrow, kTagThrow, &OnThrowPre, nullptr);
    g_reg = Reg::Pending;
    g_liveSaid = false;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (session && session->role() == N::Role::Client) RegisterWatch();
    else RetireWatch();
}

void Tick() {
    if (g_liveSaid || !OnClient() || g_reg != Reg::Registered) return;
    if (sg::NameWatchLive(kRowThrow, kTagThrow)) {
        g_liveSaid = true;
        UE_LOGI("bury: the client's shovel throw gate is live: mainPlayer_C's throwShovelItem");
    } else if (sg::NameWatchSettled(kRowThrow, kTagThrow)) {   // dead for good: its name resolved into a full table, or the class has no such body
        g_liveSaid = true;
        UE_LOGE("bury: the client's shovel throw gate is dead (resolved into a full table, or mainPlayer_C declares no throwShovelItem) -- a "
                "client's shovel throws its own dirt");
    }
}

bool OnRefused(const coop::bury_wire::Answer& answer) {
    if (g_answerHook) g_answerHook(answer.requestId, answer.reason);
    for (uint32_t& id : g_pending)
        if (id == answer.requestId) {
            id = 0;
            ++g_answered;
            UE_LOGI("bury: the host refused this client's shovel throw, request %u, reason %u", answer.requestId, static_cast<unsigned>(answer.reason));
            coop::bury_dig_client::SayReason(answer.reason);
            return true;
        }
    return false;
}

void OnDisconnect() {
    if (g_taken != 0)
        UE_LOGI("bury: this session this client's shovel threw %u time(s) with dirt on it: %u asked of the host (%u refused by the link), %u not read, "
                "%u held back by the red, %u answer(s) shown", g_taken, g_asked, g_linkRefused, g_unread, g_redHeld, g_answered);
    g_taken = g_asked = g_linkRefused = g_unread = g_redHeld = g_answered = 0;
    g_unreadSaid = false;
    for (uint32_t& id : g_pending) id = 0;
    g_pendingAt = 0;
}

void SetThrowHook(ThrowHook hook) { g_throwHook = hook; }

void SetAnswerHook(AnswerHook hook) { g_answerHook = hook; }

}  // namespace coop::bury_throw_client
