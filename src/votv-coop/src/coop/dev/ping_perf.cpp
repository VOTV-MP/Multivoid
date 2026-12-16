// coop/dev/ping_perf.cpp -- see coop/dev/ping_perf.h.

#include "coop/dev/ping_perf.h"

#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace coop::dev::ping_perf {
namespace {

namespace E  = ue_wrap::engine;
namespace DC = coop::dev::drill_chat;

constexpr const char* kHead   = "[PING-PERF] ";
constexpr uint64_t    kHalfMs = 100000;

uint64_t g_readyMs = 0;  // HOST: slot 2's world ready
int      g_said = 0;     // HOST: 1 active said, 2 stop said

void PingAhead() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return;
    const ue_wrap::FVector f = E::GetActorForwardVector(me);
    coop::ping::PingAt(at.X + f.X * 300.f, at.Y + f.Y * 300.f, at.Z - 80.f);  // false on the cooldown: tried again
}

}  // namespace

void Tick(coop::net::Session* s) {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::ping_perf);
    if (!on || !s || !s->running() || !s->connected()) return;
    if (s->role() == coop::net::Role::Host && g_said < 2) {
        if (g_readyMs == 0) {
            if (!s->IsSlotWorldReady(2)) return;
            g_readyMs = ::GetTickCount64();
            UE_LOGI("%shost: slot 2 ready; idle half", kHead);
        }
        const uint64_t ms = ::GetTickCount64() - g_readyMs;
        const char* word = g_said == 0 && ms >= kHalfMs ? "active" : g_said == 1 && ms >= 2 * kHalfMs ? "stop" : nullptr;
        if (word) {
            ++g_said;
            DC::Say(std::string(kHead) + word);
            UE_LOGI("%s%s", kHead, word);
        }
    }
    if (DC::SeenHas(std::string(kHead) + "active") && !DC::SeenHas(std::string(kHead) + "stop")) PingAhead();
}

}  // namespace coop::dev::ping_perf
