// coop/dev/erie_drill.cpp -- see coop/dev/erie_drill.h. The arm, the log, the verdict, the words, the Erie count and the
// tick; the halves are erie_drill_host.cpp and erie_drill_client.cpp.
//
// Every verdict is decided by an event: a marker the other peer sent behind the lane's own message (one ordered stream),
// or the lane's own count at the moment an ask is judged. A bound only says INVALID, and a verdict is said where it is
// decided with nothing after it.

#include "coop/dev/erie_drill.h"

#include "erie_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::erie_drill::detail {

namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;
namespace EL = coop::element;

namespace {

coop::net::Session* g_session = nullptr;
bool g_ended = false, g_started = false, g_isHost = false;
uint32_t g_markBase = 0;

char Who() { return coop::roster::LocalIsHost() ? 'H' : 'C'; }

std::string Format(const char* fmt, va_list ap) {
    char buf[500];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}

// The verdict said, the other peer told, nothing after it.
void End(RV::Outcome outcome, const std::string& text) {
    RV::Say(kTag, outcome, "%s", text.c_str());
    if (g_session) {
        if (g_isHost) DM::SendToSlot(*g_session, ActingSlot(), DM::Tag::kErie, kEnded);
        else DM::Send(*g_session, DM::Tag::kErie, kEnded);
    }
    g_ended = true;
}

}  // namespace

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::erie_drill);
        return v == "mirror" ? Arm::Mirror : v == "feed" ? Arm::Feed : v == "hit" ? Arm::Hit : v == "cut" ? Arm::Cut
             : v == "pickup" ? Arm::PickUp : v == "forged" ? Arm::Forged : v == "join" ? Arm::Join : Arm::Off;
    }();
    return arm;
}

bool On() { return CurrentArm() != Arm::Off; }
uint8_t ActingSlot() { return CurrentArm() == Arm::Join ? 2 : 1; }

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("[ERIE-DRILL] [%c] %s", Who(), text.c_str());
}

void Invalid(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    End(RV::Outcome::Invalid, text);
}

void Fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    End(RV::Outcome::Fail, text);
}

void Pass(const char* why) { End(RV::Outcome::Pass, why); }

void EndedByPeer() {
    Fact("the other peer said its verdict -- this one stops");
    g_ended = true;
}

bool Ended() { return g_ended; }
uint32_t MarkersSince() { return DM::Count(DM::Tag::kErie) - g_markBase; }
uint32_t MarkerToken(uint32_t k) { return k < MarkersSince() ? DM::TokenAt(DM::Tag::kErie, g_markBase + k) : 0u; }
bool PeerSaid(uint32_t word) {
    for (uint32_t k = 0; k < MarkersSince(); ++k)
        if (MarkerToken(k) == word) return true;
    return false;
}
uint64_t Now() { return ::GetTickCount64(); }

ErieCount CountEries(const float at[3], float radius) {
    ErieCount c;
    for (const wchar_t* cls : {L"eriePlushLive_C", L"eriePlushLive_evil_C", L"eriePlushLive_good_C"}) {
        void* found[64];
        const int n = ue_wrap::world_instances::Find(cls, found, 64);
        for (int i = 0; i < n; ++i) {
            ue_wrap::FVector q{};
            if (!ue_wrap::engine::TryGetActorLocation(found[i], q)) continue;
            const float dx = q.X - at[0], dy = q.Y - at[1], dz = q.Z - at[2];
            if (dx * dx + dy * dy + dz * dz > radius * radius) continue;
            ++c.all;
            if (EL::Registry::Get().EidForActor(found[i]) == EL::kInvalidId) ++c.unnamed;
        }
    }
    return c;
}

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    g_session = session;
    g_isHost = coop::roster::LocalIsHost();
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kErie);
    }
    if (g_ended) return;
    if (PeerSaid(kEnded)) return EndedByPeer();
    if (g_isHost) HostTick(*session);
    else ClientTick(*session);
}

void NewLife() {
    g_ended = false;
    g_markBase = DM::Count(DM::Tag::kErie);
}

}  // namespace coop::dev::erie_drill::detail

namespace coop::dev::erie_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void OnDisconnect() {
    if (!detail::On()) return;
    if (coop::roster::LocalIsHost()) detail::HostOnDisconnect();
    else detail::ClientOnDisconnect();
    detail::NewLife();
}

}  // namespace coop::dev::erie_drill
