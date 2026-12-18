// coop/dev/pyramid_drill.cpp -- the pyramid drill's arm, log, chat, verdict and tick; see coop/dev/pyramid_drill.h. The host's
// steps are pyramid_drill_host.cpp, the client's pyramid_drill_client.cpp.
//
// Every verdict is decided by an event: the lane's own counts at the client's judge, the first brain body that runs on the
// client, or a chat word the other peer said. A word is read inline while a PyramidGather is handed to the game thread, so the
// host's word carries its send count and the client waits for its own receive of that many; it never judges a receive that
// may still be queued. A bound only says INVALID, and a FAIL is said where it is decided with nothing after it.

#include "coop/dev/pyramid_drill.h"

#include "pyramid_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::pyramid_drill::detail {

namespace DC = coop::dev::drill_chat;
namespace RV = coop::rig_verdict;

namespace {

bool g_ended = false, g_armed = false;
uint64_t g_stepMs = 0;

char Who() { return coop::roster::LocalIsHost() ? 'H' : 'C'; }

// `rig: VERDICT pyrdrill-<host|client>`: the tag of the peer's role.
const char* Tag() { return coop::roster::LocalIsHost() ? "pyrdrill-host" : "pyrdrill-client"; }

// A chat line's text is cut past this, so a reason sent to the other peer is kept short.
constexpr size_t kMaxReason = 70;

}  // namespace

bool Armed() {
    static const bool on =
        coop::config::ResolveEnum(::coop::config_registry::rows::pyramid_drill) == "gather";
    return on;
}

void Fact(const char* fmt, ...) {
    char buf[600];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[PYRAMID-DRILL] [%c] %s", Who(), buf);
}

void Say(const std::string& line) { DC::Say(std::string(kPrefix) + line); }
bool Seen(const std::string& line) { return DC::SeenHas(std::string(kPrefix) + line); }
bool Rest(const std::string& prefix, std::string* rest) { return DC::SeenRestOf(std::string(kPrefix) + prefix, rest); }

void Invalid(const char* why) {
    if (g_ended) return;
    RV::Say(Tag(), RV::Outcome::Invalid, "%s", why);
    std::string word = coop::roster::LocalIsHost() ? "h-invalid " : "c-invalid ";
    word += std::string(why).substr(0, kMaxReason);
    Say(word);
    g_ended = true;
}

void Fail(const char* fmt, ...) {
    if (g_ended) return;
    char buf[600];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    RV::Say(Tag(), RV::Outcome::Fail, "%s", buf);
    std::string word = coop::roster::LocalIsHost() ? "h-fail " : "c-fail ";
    word += std::string(buf).substr(0, kMaxReason);
    Say(word);
    g_ended = true;
}

void Pass(const char* why) {
    if (g_ended) return;
    RV::Say(Tag(), RV::Outcome::Pass, "%s", why);
    g_ended = true;
}

bool Ended() { return g_ended; }
void Go() { g_stepMs = ::GetTickCount64(); }

bool Late(const char* why, uint64_t boundMs) {
    if (::GetTickCount64() - g_stepMs <= boundMs) return false;
    Invalid(why);
    return true;
}

bool HostMayStart(coop::net::Session& s) { return s.IsSlotWorldReady(1); }

bool ClientMayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() &&
           coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void ArmFirstTick() {
    if (g_armed) return;
    g_armed = true;
    Go();
    DC::SeenHas(kPrefix);  // the first read starts the chat history
}

void ResetAll() {
    g_ended = g_armed = false;
    g_stepMs = 0;
    ResetHost();
    ResetClient();
}

}  // namespace coop::dev::pyramid_drill::detail

namespace coop::dev::pyramid_drill {

void Tick(coop::net::Session* session) {
    namespace pd = detail;
    if (!session || !pd::Armed() || pd::Ended()) return;
    pd::ArmFirstTick();
    if (coop::roster::LocalIsHost()) pd::HostTick(*session);
    else pd::ClientTick(*session);
}

void OnDisconnect() { detail::ResetAll(); }

}  // namespace coop::dev::pyramid_drill
