// coop/dev/blackfog_probe.cpp -- [dev] the host rolls a black fog (the blackfog_drill row on both peers, with
// VOTVCOOP_CAN_DIR on both), for GitHub issue "Black fog (blackFog_C) the host rolls never reaches the client".
//
// Each step ends on an event, never a clock: the client's mark that its world is up, the host's fog standing, the
// client's fog standing. The host says the one verdict, `rig: VERDICT blackfog PASS|FAIL|INVALID`:
//   PASS     the client holds as many black fogs as the host does while the host's still stands.
//   FAIL     the host's fog ended and the client never held one: after that edge nothing can change (the host's fog is a
//            fade-in, about three minutes and a fade-out; the client's copy is made from the host's start edge).
//   INVALID  the event did not fire, or a peer's mark never came.
// The fog's own clock fades the client's copy out near the host's end, so the end edge is not judged here: the lane's
// end-edge destroy is the same call the start edge's guard reads.
// Red arm: blackfog_lane_off (the host sends no black fog bit).

#include "coop/dev/blackfog_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/event_trigger.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "harness/autotest/peer_signal.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <windows.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace coop::dev::blackfog_probe {
namespace {

namespace R = ue_wrap::reflection;
namespace OI = ue_wrap::object_index;
namespace PS = harness::autotest::peer_signal;
using coop::rig_verdict::Outcome;

constexpr const char* kTag = "blackfog";
constexpr uint64_t kBoundMs = 900000;   // a phase that ends on no event says INVALID after this; never a pass or a fail
constexpr uint64_t kReadEveryMs = 250;

uint64_t Now() { return ::GetTickCount64(); }

bool On() {
    static const bool v = ::coop::config::ResolveFlag(::coop::config_registry::rows::blackfog_drill);
    return v;
}

int Live(const wchar_t* cls) {
    int n = 0;
    OI::DrainAll();
    if (void* c = OI::ClassByName(cls))
        OI::ForEachInstance(c, [](void* ctx, void* o, int32_t) {
            if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) ++*static_cast<int*>(ctx);
        }, &n);
    return n;
}

// This peer's world is up and past its join (the host: with a client's world ready).
bool WorldUp(coop::net::Session& s, bool host) {
    if (OI::Backlog() != 0 || !coop::players::Registry::Get().Local()) return false;
    if (host) {
        for (int slot = 1; slot < coop::net::kMaxPeers; ++slot)
            if (s.IsSlotWorldReady(slot)) return true;
        return false;
    }
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

enum class Ph { Arrive, Fire, HostFog, AwaitClient, ClientWait, ClientFog, Done };
Ph g_ph = Ph::Arrive;
uint64_t g_phaseAt = 0, g_nextRead = 0;
int g_hostFogs = 0;
bool g_hostHadFog = false;

void Go(Ph p) {
    g_ph = p;
    g_phaseAt = Now();
}

void Say(Outcome o, const char* what) {
    coop::rig_verdict::Say(kTag, o, "%s", what);
    g_ph = Ph::Done;
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!On() || g_ph == Ph::Done || !session || !session->running() || !session->connected()) return;
    const bool host = session->role() == coop::net::Role::Host;
    std::string text;

    if (g_ph == Ph::Arrive) {
        if (!WorldUp(*session, host)) return;
        if (!PS::Begin(kTag)) { g_ph = Ph::Done; return; }   // says its own INVALID line
        g_phaseAt = Now();
        UE_LOGI("[BLACKFOG] armed on the %s", host ? "host" : "client");
        Go(host ? Ph::Fire : Ph::ClientWait);
        return;
    }
    if (Now() - g_phaseAt > kBoundMs && host) { Say(Outcome::Invalid, "no event within the bound"); return; }
    if (Now() < g_nextRead) return;
    g_nextRead = Now() + kReadEveryMs;

    switch (g_ph) {
    case Ph::Fire: {
        if (!PS::Peek("bf_up", text)) return;   // the client's world is up
        bool ok = false;
        for (const auto& ev : coop::dev::event_trigger::Events())
            if (std::strcmp(ev.name, "spawnBlackFog") == 0) ok = coop::dev::event_trigger::Trigger(ev);
        UE_LOGI("[BLACKFOG] host: spawnBlackFog fired (ok=%d)", ok ? 1 : 0);
        if (!ok) { Say(Outcome::Invalid, "spawnBlackFog did not fire"); return; }
        Go(Ph::HostFog);
        return;
    }
    case Ph::HostFog:
        g_hostFogs = Live(L"blackFog_C");
        if (g_hostFogs <= 0) return;   // the event's spawn is the host's own fog standing
        g_hostHadFog = true;
        PS::Mark("bf_host", std::to_string(g_hostFogs));
        UE_LOGI("[BLACKFOG] host: %d black fog(s) stand; waiting for the client's", g_hostFogs);
        Go(Ph::AwaitClient);
        return;
    case Ph::AwaitClient:
        if (PS::Peek("bf_client", text)) {   // the client's own count, read equal to the host's
            UE_LOGI("[BLACKFOG] host: the client holds %d black fog(s), the host's %d", std::atoi(text.c_str()), g_hostFogs);
            Say(Outcome::Pass, "the client holds the host's black fog(s)");
            return;
        }
        // The host's fog ended and no mark of the client's holding one: its copy is made from the host's start edge.
        if (g_hostHadFog && Live(L"blackFog_C") == 0) Say(Outcome::Fail, "the host's black fog ended and the client never held one");
        return;
    case Ph::ClientWait:
        // Marked until the host's answer is read: a peer that began later reads only a mark written after its own start.
        PS::Mark("bf_up");
        if (!PS::Peek("bf_host", text)) return;
        g_hostFogs = std::atoi(text.c_str());
        Go(Ph::ClientFog);
        return;
    case Ph::ClientFog:
        if (Live(L"blackFog_C") != g_hostFogs) return;
        PS::Mark("bf_client", std::to_string(Live(L"blackFog_C")));
        UE_LOGI("[BLACKFOG] client: holds %d black fog(s), as the host's", g_hostFogs);
        g_ph = Ph::Done;
        return;
    default:
        return;
    }
}

}  // namespace coop::dev::blackfog_probe
