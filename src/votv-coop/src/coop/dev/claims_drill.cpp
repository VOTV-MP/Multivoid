// coop/dev/claims_drill.cpp -- see coop/dev/claims_drill.h. The arm, the verdict, the markers, the observed table changes and the
// tick; the halves are claims_drill_host.cpp (the judge) and claims_drill_client.cpp (the lane and its steps).
//
// Every verdict is decided by an event: a change of the claim table as the observer saw it, or a marker the other peer sent behind
// it (one ordered stream). A bound only says INVALID, and a verdict is said where it is decided with nothing after it.

#include "coop/dev/claims_drill.h"

#include "claims_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

namespace coop::dev::claims_drill::detail {

namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;
namespace DO = coop::device_occupancy;

namespace {

coop::net::Session* g_session = nullptr;
bool g_ended = false, g_started = false, g_isHost = false;
uint32_t g_markBase = 0;

// The observed changes, in the order they happened; the tick takes them one by one. Past the cap the drill says INVALID.
constexpr size_t kMaxEvents = 4096;
std::vector<Ev> g_events;
size_t g_next = 0;
bool g_overflowed = false;

char Who() { return coop::roster::LocalIsHost() ? 'H' : 'C'; }

std::string Format(const char* fmt, va_list ap) {
    char buf[500];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}

// The verdict said, the other peer told, nothing after it.
void End(RV::Outcome outcome, const std::string& text) {
    RV::Say(kTag, outcome, "%s", text.c_str());
    if (g_session) Send(*g_session, g_isHost ? 1 : 0, kEnded);
    g_ended = true;
}

void Observe(const DO::dev::Event& e) {
    if (g_ended) return;
    if (g_events.size() >= kMaxEvents) {
        g_overflowed = true;
        return;
    }
    Ev ev;
    ev.what = e.what;
    ev.key = e.key;
    ev.slot = e.slot;
    ev.gen = e.gen;
    ev.reason = e.reason;
    ev.markers = DM::Count(DM::Tag::kClaims);
    ev.ms = Now();
    g_events.push_back(std::move(ev));
}

}  // namespace

Leg CurrentLeg() {
    static const Leg leg = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::claims_drill);
        return v == "lane" ? Leg::Lane : v == "end" ? Leg::End : v == "bound" ? Leg::Bound : v == "refuse" ? Leg::Refuse
             : v == "classes" ? Leg::Classes : v == "flood" ? Leg::Flood : Leg::Off;
    }();
    return leg;
}

bool On() { return CurrentLeg() != Leg::Off; }
bool IsHostRole() { return g_isHost; }

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("[CLAIMS-DRILL] [%c] %s", Who(), text.c_str());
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

void Pass(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    End(RV::Outcome::Pass, text);
}

void EndedByPeer() {
    Fact("the other peer said its verdict -- this one stops");
    g_ended = true;
}

bool Ended() { return g_ended; }
uint64_t Now() { return ::GetTickCount64(); }

void MarkBase() { g_markBase = DM::Count(DM::Tag::kClaims); }
uint32_t MarkersSince() { return DM::Count(DM::Tag::kClaims) - g_markBase; }
uint32_t MarkerToken(uint32_t k) { return k < MarkersSince() ? DM::TokenAt(DM::Tag::kClaims, g_markBase + k) : 0u; }
bool PeerEnded() { return PeerSaid(kEnded); }
bool PeerSaid(uint32_t word) {
    for (uint32_t k = 0; k < MarkersSince(); ++k)
        if (MarkerToken(k) == word) return true;
    return false;
}
bool PeerSaidBefore(uint32_t word, uint32_t stamp) {
    for (uint32_t k = 0; k < MarkersSince() && g_markBase + k < stamp; ++k)
        if (MarkerToken(k) == word) return true;
    return false;
}

bool Send(coop::net::Session& s, int toSlot, uint32_t word) {
    return g_isHost ? DM::SendToSlot(s, toSlot, DM::Tag::kClaims, word) : DM::Send(s, DM::Tag::kClaims, word);
}

bool PopEvent(Ev& out) {
    if (g_next >= g_events.size()) {
        g_events.clear();
        g_next = 0;
        return false;
    }
    out = std::move(g_events[g_next++]);
    return true;
}

bool HasPrefix(const std::wstring& key, const wchar_t* prefix) {
    return key.compare(0, std::wcslen(prefix), prefix) == 0;
}

void NewLife() {
    g_ended = false;
    g_overflowed = false;
    g_events.clear();
    g_next = 0;
    MarkBase();
}

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    g_session = session;
    g_isHost = coop::roster::LocalIsHost();
    if (!g_started) {
        g_started = true;
        DM::Enable();
        MarkBase();
        DO::dev::SetObserver(&Observe);
    }
    if (g_ended) return;
    if (g_overflowed) return Invalid("the claim table's changes outran the drill's queue");
    if (g_isHost) HostTick(*session);
    else ClientTick(*session);
}

}  // namespace coop::dev::claims_drill::detail

namespace coop::dev::claims_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void OnDisconnect() {
    if (!detail::On()) return;
    if (detail::IsHostRole()) detail::HostOnDisconnect();
    else detail::ClientOnDisconnect();
}

}  // namespace coop::dev::claims_drill
