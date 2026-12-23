// coop/player/plate_right.cpp -- see coop/player/plate_right.h.

#include "coop/player/plate_right.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/net/session_serial.h"
#include "coop/notice/hint_feed.h"
#include "coop/permissions/grants_core.h"
#include "coop/session/local_grants.h"
#include "coop/session/rig_ready.h"

#include "l10n/l10n.h"
#include "l10n/mark.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace coop::plate_right {
namespace {

namespace LG = coop::session::local_grants;

coop::net::Session* g_session = nullptr;
// What the last bits write found, and the session it was found in: a new session starts from "allowed", so
// its first denial is said even when the session before it ended denied.
bool g_denied = false;
uint32_t g_serial = 0;
// The session whose world is up here, and the one whose line is owed for want of a world: both are told apart by
// the session's serial, so a session that ends takes what it owed with it.
uint32_t g_worldSerial = 0;
uint32_t g_owedSerial = 0;
uint32_t g_devSaid = 0;   // [dev] the mute drill's read

// The stored choice is read when the line is said: it concerns a player who chose to hide.
void SayIfHiding() {
    if (!coop::config::ResolveFlag(::coop::config_registry::rows::nameplate)) SayDenied();
}

void OnBits(uint32_t serial, uint32_t /*bits*/) {
    const bool denied = DeniedHere();
    const bool was = g_denied && g_serial == serial;
    g_denied = denied;
    g_serial = serial;
    if (!denied || was) return;
    UE_LOGI("plate_right: the server does not let this player hide the nameplate");
    // A joiner gets its bits before its world, where nobody would read the line.
    if (g_worldSerial == serial) SayIfHiding();
    else g_owedSerial = serial;
}

// `joined` is a client's world up with the join cover gone.
void OnMilestone(const char* milestone) {
    if (!milestone || std::strcmp(milestone, "joined") != 0) return;
    g_worldSerial = coop::net::session_serial::Current();
    if (g_owedSerial != g_worldSerial) return;
    g_owedSerial = 0;
    if (DeniedHere()) SayIfHiding();  // still denied: the right may have been given back meanwhile
}

}  // namespace

void Install(coop::net::Session* session) {
    UE_ASSERT_GAME_THREAD("plate_right::Install");
    g_session = session;
    LG::AddBitsObserver(&OnBits);
    coop::rig_ready::milestones.Add(&OnMilestone);
}

bool DeniedHere() {
    if (!g_session || !g_session->running() || g_session->role() != coop::net::Role::Client) return false;
    if (LG::AppliedSerial() != coop::net::session_serial::Current()) return false;
    return !LG::Has(coop::permissions::grants::Projected::PlateHide);
}

const char* DeniedLine() { return L10N_MARK("This server does not let you hide your nameplate."); }

void SayDenied() {
    ++g_devSaid;
    coop::hint_feed::Say(std::string(l10n::T(DeniedLine())), coop::hint_feed::Kind::Refusal);
}

uint32_t DevSaidCount() { return g_devSaid; }

}  // namespace coop::plate_right
