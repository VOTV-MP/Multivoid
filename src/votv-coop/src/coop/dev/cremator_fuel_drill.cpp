// coop/dev/cremator_fuel_drill.cpp -- see coop/dev/cremator_fuel_drill.h. The arm, the log, the verdict, the words, the machine read
// and the tick; the halves are cremator_fuel_drill_host.cpp and cremator_fuel_drill_client.cpp.
//
// Every verdict is decided by an event: a marker the other peer sent behind the lane's own message (one ordered stream), or the
// lane's own count at the moment its state or record is applied. A bound only says INVALID, and a verdict is said where it is
// decided with nothing after it.

#include "coop/dev/cremator_fuel_drill.h"

#include "cremator_fuel_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/cremator.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::cremator_fuel_drill::detail {

namespace RV = coop::rig_verdict;
namespace C  = ue_wrap::cremator;
namespace DM = coop::dev::drill_marker;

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
    if (g_session) DM::Send(*g_session, DM::Tag::kCrematorFuel, kEnded);
    g_ended = true;
}

}  // namespace

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::cremator_fuel_drill);
        return v == "valve" ? Arm::Valve : v == "fill" ? Arm::Fill : v == "burn" ? Arm::Burn : v == "join" ? Arm::Join : v == "cangate" ? Arm::CanGate : Arm::Off;
    }();
    return arm;
}

bool On() { return CurrentArm() != Arm::Off; }
bool IsHostRole() { return g_isHost; }

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("[CREMFUEL-DRILL] [%c] %s", Who(), text.c_str());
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

void Pass(const char* why) {
    RV::Say(kTag, RV::Outcome::Pass, "%s", why);
    if (g_session) DM::Send(*g_session, DM::Tag::kCrematorFuel, kEnded);
    g_ended = true;
}

void EndedByPeer() {
    Fact("the other peer said its verdict -- this one stops");
    g_ended = true;
}

bool Ended() { return g_ended; }

void MarkBase() { g_markBase = DM::Count(DM::Tag::kCrematorFuel); }
uint32_t MarkersSince() { return DM::Count(DM::Tag::kCrematorFuel) - g_markBase; }
uint32_t MarkerToken(uint32_t k) { return k < MarkersSince() ? DM::TokenAt(DM::Tag::kCrematorFuel, g_markBase + k) : 0u; }
bool PeerEnded() { return PeerSaid(kEnded); }
bool PeerSaid(uint32_t word) {
    for (uint32_t k = 0; k < MarkersSince(); ++k)
        if (MarkerToken(k) == word) return true;
    return false;
}

uint64_t Now() { return ::GetTickCount64(); }

uint32_t DataWord(bool pouring, bool nozzle, float amount) {
    const float clamped = amount < 0.f ? 0.f : amount;
    const uint32_t tenths = static_cast<uint32_t>(clamped * 10.f + 0.5f) & kTenthsMask;
    return kData | (pouring ? kPouringBit : 0u) | (nozzle ? kNozzleBit : 0u) | tenths;
}
bool PouringOf(uint32_t word) { return (word & kPouringBit) != 0; }
bool NozzleOf(uint32_t word) { return (word & kNozzleBit) != 0; }
float AmountOf(uint32_t word) { return static_cast<float>(word & kTenthsMask) / 10.f; }

uint32_t KeyWord(const std::wstring& key) {
    uint32_t h = 2166136261u;   // FNV-1a over the key's UTF-16 units
    for (const wchar_t ch : key) {
        h ^= static_cast<uint32_t>(ch);
        h *= 16777619u;
    }
    return (h & 0x0FFFFFFFu) | kKeyBit;
}

bool IsKeyWord(uint32_t word) { return (word & 0xE0000000u) == 0 && (word & kKeyBit) != 0; }

bool ReadMachine(void* cremator, MachineView& out) {
    return C::ReadGasAmount(cremator, out.gas) && C::ReadPouring(cremator, out.pouring) && C::ReadNozzleInGasCan(cremator, out.nozzle);
}

void* MachineOfWord(uint32_t word) {
    void* found[64];
    const int n = ue_wrap::world_instances::Find(L"cremator_C", found, 64);
    for (int i = 0; i < n; ++i) {
        const std::wstring key = coop::interactable_sync::CrematorKey(found[i]);
        if (!key.empty() && KeyWord(key) == word) return found[i];
    }
    return nullptr;
}

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    g_session = session;
    g_isHost = coop::roster::LocalIsHost();
    if (!g_started) {
        g_started = true;
        DM::Enable();
        MarkBase();
    }
    if (g_ended) return;
    if (g_isHost) HostTick(*session);
    else ClientTick(*session);
}

void NewLife() {
    g_ended = false;
    MarkBase();
}

}  // namespace coop::dev::cremator_fuel_drill::detail

namespace coop::dev::cremator_fuel_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void OnDisconnect() {
    if (!detail::On()) return;
    if (detail::IsHostRole()) detail::HostOnDisconnect();
    else detail::ClientOnDisconnect();
}

}  // namespace coop::dev::cremator_fuel_drill
