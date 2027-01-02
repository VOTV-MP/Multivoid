// coop/dev/vending_drill.cpp -- see coop/dev/vending_drill.h. The arm, the log, the verdict, the machine read and the tick; the
// halves are vending_drill_host.cpp and vending_drill_client.cpp.
//
// Every verdict is decided by an event: a marker the other peer sent behind the lane's own message (one ordered stream), or the
// lane's own count at the moment its state or answer is applied. A bound only says INVALID, and a verdict is said where it is
// decided with nothing after it.

#include "coop/dev/vending_drill.h"

#include "vending_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::vending_drill::detail {

namespace RV = coop::rig_verdict;
namespace R  = ue_wrap::reflection;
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
    if (g_session) DM::Send(*g_session, DM::Tag::kVending, kEnded);
    g_ended = true;
}

template <typename T>
struct Arr {
    T* data;
    int32_t num, max;
};

}  // namespace

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::vending_drill);
        return v == "coin" ? Arm::Coin : v == "buy" ? Arm::Buy : v == "join" ? Arm::Join : v == "refused" ? Arm::Refused
               : v == "recordgate" ? Arm::RecordGate : v == "staged" ? Arm::Staged : Arm::Off;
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
    UE_LOGI("[VENDING-DRILL] [%c] %s", Who(), text.c_str());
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
    if (g_session) DM::Send(*g_session, DM::Tag::kVending, kEnded);
    g_ended = true;
}

void EndedByPeer() {
    Fact("the other peer said its verdict -- this one stops");
    g_ended = true;
}

bool Ended() { return g_ended; }

void MarkBase() { g_markBase = DM::Count(DM::Tag::kVending); }
uint32_t MarkersSince() { return DM::Count(DM::Tag::kVending) - g_markBase; }
uint32_t MarkerToken(uint32_t k) { return k < MarkersSince() ? DM::TokenAt(DM::Tag::kVending, g_markBase + k) : 0u; }
bool PeerEnded() { return PeerSaid(kEnded); }
bool PeerSaid(uint32_t word) {
    for (uint32_t k = 0; k < MarkersSince(); ++k)
        if (MarkerToken(k) == word) return true;
    return false;
}

uint64_t Now() { return ::GetTickCount64(); }

bool ReadMachine(void* machine, MachineView& out) {
    if (!machine || !R::IsLive(machine)) return false;
    void* const k = R::ClassOf(machine);
    const int32_t ob = R::FindPropertyOffset(k, L"balance"), oa = R::FindPropertyOffset(k, L"retarget_amounts"),
                  op = R::FindPropertyOffset(k, L"retarget_prices"), oi = R::FindPropertyOffset(k, L"retarget_items");
    if (ob < 0 || oa < 0 || op < 0 || oi < 0) return false;
    const char* const base = static_cast<const char*>(machine);
    const Arr<int32_t>& amounts = *reinterpret_cast<const Arr<int32_t>*>(base + oa);
    const Arr<int32_t>& prices = *reinterpret_cast<const Arr<int32_t>*>(base + op);
    const Arr<int32_t>& items = *reinterpret_cast<const Arr<int32_t>*>(base + oi);   // FNames are 8 bytes: only its count is read
    if (amounts.num < 0 || prices.num < 0 || items.num < 0 || (amounts.num > 0 && !amounts.data) || (prices.num > 0 && !prices.data))
        return false;
    out.balance = *reinterpret_cast<const int32_t*>(base + ob);
    out.items = items.num;
    out.stock = kItem < amounts.num ? amounts.data[kItem] : -1;
    out.price = kItem < prices.num ? prices.data[kItem] : -1;
    return true;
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

}  // namespace coop::dev::vending_drill::detail

namespace coop::dev::vending_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void NoteCaptured(int peerSlot) {
    if (detail::On()) detail::HostNoteCaptured(peerSlot);
}

void OnDisconnect() {
    if (!detail::On()) return;
    if (detail::IsHostRole()) detail::HostOnDisconnect();
    else detail::ClientOnDisconnect();
}

}  // namespace coop::dev::vending_drill
