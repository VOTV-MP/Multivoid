// coop/dev/bulk_drill.cpp -- see coop/dev/bulk_drill.h: the drill's arming, its verdict, its markers and its tick.

#include "coop/dev/bulk_drill.h"

#include "bulk_drill_detail.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>

namespace coop::dev::bulk_drill_detail {
namespace {

namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;

bool g_over = false;

// The markers. `g_seen` counts the ones this peer has taken; one token goes out at a time and is retried until the session
// takes it (a marker is refused while the link has no room, which a 24 MiB stream can cause).
uint32_t g_seen = 0;
uint32_t g_out = 0;
bool g_outPending = false;

void Emit(bool warn, const char* head, const char* fmt, va_list ap) {
    char text[300];
    std::vsnprintf(text, sizeof(text), fmt, ap);
    if (warn) UE_LOGW("[BULK-DRILL] [%c] %s%s", Who(), head, text);
    else UE_LOGI("[BULK-DRILL] [%c] %s%s", Who(), head, text);
}

// The drill's end, said once. The first FAIL, PASS or INVALID stops every later leg on this peer.
void End(RV::Outcome o, const char* fmt, va_list ap) {
    if (g_over) return;
    g_over = true;
    char why[300];
    std::vsnprintf(why, sizeof(why), fmt, ap);
    RV::Say(kVerdictTag, o, "%s", why);
}

}  // namespace

bool IsHost() { return coop::roster::LocalIsHost(); }
char Who() { return IsHost() ? 'H' : 'C'; }
uint64_t NowMs() { return ::GetTickCount64(); }
bool IsOver() { return g_over; }

void Note(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Emit(false, "", fmt, ap);
    va_end(ap);
}

void Fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Emit(true, "FAIL ", fmt, ap);
    va_end(ap);
    va_start(ap, fmt);
    End(RV::Outcome::Fail, fmt, ap);
    va_end(ap);
}

void Invalid(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Emit(true, "INVALID ", fmt, ap);
    va_end(ap);
    va_start(ap, fmt);
    End(RV::Outcome::Invalid, fmt, ap);
    va_end(ap);
}

void Pass(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    Emit(false, "PASS ", fmt, ap);
    va_end(ap);
    va_start(ap, fmt);
    End(RV::Outcome::Pass, fmt, ap);
    va_end(ap);
}

bool TakeToken(uint32_t& token) {
    const uint32_t n = DM::Count(DM::Tag::kBulk);
    if (n == g_seen) return false;
    g_seen = n;
    token = DM::Last(DM::Tag::kBulk);
    return true;
}

void QueueToken(uint32_t token) {
    g_out = token;
    g_outPending = true;
}

bool TokenPending() { return g_outPending; }

void PumpToken(coop::net::Session& s, int toSlot) {
    if (!g_outPending) return;
    const bool sent = toSlot > 0 ? DM::SendToSlot(s, toSlot, DM::Tag::kBulk, g_out) : DM::Send(s, DM::Tag::kBulk, g_out);
    if (sent) g_outPending = false;
}

}  // namespace coop::dev::bulk_drill_detail

namespace coop::dev::bulk_drill {
namespace D = coop::dev::bulk_drill_detail;

namespace {
bool g_started = false;
}  // namespace

bool IsEnabled() {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::bulk_drill) == "1";
    return on;
}

void Install(coop::net::Session*) {
    if (IsEnabled()) D::RegisterTypes();
}

void Tick(coop::net::Session* session) {
    if (!IsEnabled() || !session || D::IsOver()) return;
    // The host's drill ticks for as long as its session runs: its life-2 PASS, the disconnect leg and the host-skip leg are
    // decided by the client leaving, which turns connected() false within a net pass. A client ticks only while linked.
    if (D::IsHost() ? !session->running() : !session->connected()) return;
    if (!g_started) {
        g_started = true;
        coop::dev::drill_marker::Enable();
        D::Note("started: the %s", D::IsHost() ? "host conducts" : "client follows");
    }
    if (D::IsHost()) D::HostTick(*session);
    else D::ClientTick(*session);
}

void OnDisconnect() {
    if (!IsEnabled()) return;
    if (D::IsHost()) D::HostLinkClosed();
    else D::ClientReset();
}

}  // namespace coop::dev::bulk_drill
