// coop/dev/away_drill.cpp -- see coop/dev/away_drill.h. The row, the two ticks, the verdict, the words and the window.

#include "coop/dev/away_drill.h"

#include "away_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/game_window.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/away_state.h"
#include "coop/player/local_streams.h"
#include "coop/player/players_registry.h"
#include "ui/nameplate_compose.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <optional>

namespace coop::dev::away_drill {
namespace detail {
namespace {

namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;

coop::net::Session* g_session = nullptr;
bool g_started = false;              // the hook is on
bool g_ended = false;                // a verdict was said, or the other peer said one
bool g_paired = false;               // the other peer has said a word
uint64_t g_ticks = 0;
uint64_t g_since = 0;                // when the current wait began
uint64_t g_boundMs = kJoinBoundMs;
const char* g_missing = "this peer's away clock ticking (its pose is streamed)";
uint32_t g_read = 0;                 // markers taken from the ring
HWND g_minimised = nullptr;

bool IsHost() { return g_session && g_session->role() == coop::net::Role::Host; }
const char* Peer() { return IsHost() ? "host" : "guest"; }

// Everything the drill changed, put back.
void Restore() {
    coop::away_state::DevFront(std::nullopt);
    coop::away_state::DevIgnoreMenu(false);
    coop::away_state::DevAfterTick(nullptr);
    coop::local_streams::DevNoAwayBit(false);
    ui::nameplate_compose::DevNeverCollapse(false);
    RestoreWindow();
}

// The other peer has said the verdict: this one puts its things back and says nothing.
void HearStop() {
    for (uint32_t i = g_read; i < DM::Count(DM::Tag::kAway); ++i) {
        if (static_cast<Word>(DM::TokenAt(DM::Tag::kAway, i) >> 24) != Word::Stop) continue;
        g_ended = true;
        Say("stops: the other peer has said its verdict");
        Restore();
        return;
    }
}

void AfterAwayTick(uint64_t nowMs) {
    if (g_ended || !g_session) return;
    ++g_ticks;
    if (IsHost()) HostTick(nowMs);
    else GuestTick(nowMs);
}

}  // namespace

void Say(const char* fmt, ...) {
    char buf[500];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    UE_LOGI("away_drill: %s %s", Peer(), buf);
}

void Verdict(RV::Outcome o, const char* fmt, ...) {
    if (g_ended) return;
    g_ended = true;
    char why[320];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    if (o == RV::Outcome::Pass) UE_LOGI("away_drill: %s PASS: %s", Peer(), why);
    else UE_LOGW("away_drill: %s %s: %s", Peer(), o == RV::Outcome::Fail ? "FAIL" : "INVALID", why);
    if (g_session && g_session->connected()) Send(Word::Stop);
    Restore();
    RV::Say("away", o, "%s", why);
    ue_wrap::log::Flush();
}

void Advance(const char* missing, uint64_t boundMs) {
    g_missing = missing;
    g_boundMs = boundMs;
    g_since = coop::away_state::NowMs();
}

coop::net::Session& TheSession() { return *g_session; }
uint64_t Ticks() { return g_ticks; }
uint64_t Since() { return g_since; }

void Send(Word w, uint32_t value) {
    const uint32_t token = (static_cast<uint32_t>(w) << 24) | (value & 0xFFFFFF);
    const bool sent = IsHost() ? DM::SendToSlot(*g_session, kGuestSlot, DM::Tag::kAway, token)
                               : DM::Send(*g_session, DM::Tag::kAway, token);
    if (!sent && w != Word::Stop) Verdict(RV::Outcome::Invalid, "the session refused a drill marker");
}

bool TakeWord(Word& w, uint32_t& value) {
    if (g_read >= DM::Count(DM::Tag::kAway)) return false;
    const uint32_t token = DM::TokenAt(DM::Tag::kAway, g_read++);
    w = static_cast<Word>(token >> 24);
    value = token & 0xFFFFFF;
    g_paired = true;
    return true;
}

bool Expect(Word w, uint32_t* value) {
    Word got{};
    uint32_t v = 0;
    if (!TakeWord(got, v)) return false;
    if (got != w) {
        Verdict(RV::Outcome::Invalid, "the other peer said word %u where %u was due", static_cast<unsigned>(got),
                static_cast<unsigned>(w));
        return false;
    }
    if (value) *value = v;
    return true;
}

void MinimiseWindow() {
    const HWND window = coop::dev::game_window::GameWindow();
    if (!window) {
        Verdict(RV::Outcome::Invalid, "this peer has no game window to minimise");
        return;
    }
    g_minimised = window;
    ::ShowWindow(window, SW_SHOWMINNOACTIVE);
}

void RestoreWindow() {
    if (!g_minimised) return;
    ::ShowWindow(g_minimised, SW_SHOWNOACTIVATE);
    g_minimised = nullptr;
}

namespace {

void Drive(coop::net::Session* session) {
    g_session = session;
    if (g_ended || !session) return;
    // The host starts alone, so it sees itself away before the guest comes; the guest once it is connected.
    const bool host = session->role() == coop::net::Role::Host;
    if (!g_started) {
        if (!(host ? session->running() : session->connected())) return;
        if (!host && coop::players::Registry::Get().LocalPeerId() != kGuestSlot) return;
        g_started = true;
        DM::Enable();
        g_read = DM::Count(DM::Tag::kAway);
        g_since = coop::away_state::NowMs();
        coop::away_state::DevAfterTick(&AfterAwayTick);
        return;
    }
    HearStop();
    if (g_ended) return;
    if (g_paired && !session->connected()) {
        Verdict(RV::Outcome::Invalid, "the other peer left during the drill");
        return;
    }
    if (coop::away_state::NowMs() - g_since > g_boundMs)
        Verdict(RV::Outcome::Invalid, "within %llu s there was no %s", static_cast<unsigned long long>(g_boundMs / 1000), g_missing);
}

}  // namespace

// A stopped session ticks no drill. A host whose guest left lives on, and Drive says that itself.
void SessionEnded() {
    if (!g_started || !g_session || g_session->running()) return;
    Verdict(RV::Outcome::Invalid, "the session ended during the drill");
}

}  // namespace detail

void OnDisconnect() { detail::SessionEnded(); }

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveEnum(::coop::config_registry::rows::away_drill) == "on";
    if (!on) return;
    detail::Drive(session);
}

}  // namespace coop::dev::away_drill
