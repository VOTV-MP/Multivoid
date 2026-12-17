// coop/dev/blackfog_probe.cpp -- [dev] the host rolls a black fog (the blackfog_drill row on both peers, with
// VOTVCOOP_CAN_DIR on both), for GitHub issue "Black fog (blackFog_C) the host rolls never reaches the client".
//
// Each step ends on an event, never a clock: the client's mark that its world is up, the host's fog standing, the client's
// fog standing, the host's fog gone, the client's copy gone. The host says the one verdict, `rig: VERDICT blackfog
// PASS|FAIL|INVALID`:
//   FAIL     at once when it is known: the host's fog ended and the client never held one; or the client's copy is gone and
//            birber->noBirb is still set, or the client's own copy made eyes, or the host's fog made eyes and the client
//            showed none of them (coop/creatures/owner_entity_sync's mirrors).
//   PASS     the client held the host's fog and, once its copy was gone, noBirb was restored, no eyes of its own were made and
//            it showed the host's (the copy's own fade ran: a destroy from outside leaves noBirb where the fade was).
//   INVALID  the event did not fire, a read could not be made, or a peer's mark never came: a time bound only says this.
// blackfog_drill=midjoin makes the host fire as soon as its world is up, so the client joins while the fog runs.
// Red arms: blackfog_lane_off (the host sends no black fog bit), owner_entity_beginplay_off (the host's eyes are not owned).

#include "coop/dev/blackfog_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/owner_entity_sync.h"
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
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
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
constexpr uint64_t kMarkEveryMs = 2000;  // the host's word, said again: a peer that began later reads only a mark written after

uint64_t Now() { return ::GetTickCount64(); }

enum class Mode { Off, On, MidJoin };

Mode DrillMode() {
    static const Mode m = [] {
        const std::string v = ::coop::config::ResolveEnum(::coop::config_registry::rows::blackfog_drill);
        return v == "on" ? Mode::On : v == "midjoin" ? Mode::MidJoin : Mode::Off;
    }();
    return m;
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

template <class T>
bool ReadAt(void* obj, const wchar_t* field, T& out) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), field) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(T));
    return true;
}

// What the fog's set() writes that this probe reads back: birber->noBirb. False when it does not read (the instrument is
// broken: INVALID, never a FAIL); `failed` then names the read that did not. The set() loop over the ambience triggers is not
// read: ambienceMastter_C is absent from this build's level, so that loop is a no-op on every peer.
bool ReadNoBirb(bool& noBirb, char (&failed)[96]) {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* birber = nullptr;
    int32_t boff = -1;
    uint8_t mask = 0;
    if (!gm) { std::snprintf(failed, sizeof(failed), "the gamemode"); return false; }
    if (!ReadAt(gm, L"birber", birber)) { std::snprintf(failed, sizeof(failed), "gamemode->birber (no such field)"); return false; }
    if (!birber) { std::snprintf(failed, sizeof(failed), "gamemode->birber (null)"); return false; }
    if (!R::FindBoolProperty(R::ClassOf(birber), L"noBirb", boff, mask) || boff < 0) {
        std::snprintf(failed, sizeof(failed), "birber->noBirb (no such field)");
        return false;
    }
    noBirb = (static_cast<const uint8_t*>(birber)[boff] & mask) != 0;   // a bool of the blueprint is one bit of a packed byte
    return true;
}

// One line of what the probe reads: the gamemode, its birber, and noBirb (or the read that failed). Said at the arm and at
// the judge on every peer.
void Census(const char* when, bool host) {
    bool noBirb = false;
    char failed[96] = {};
    const bool read = ReadNoBirb(noBirb, failed);
    void* birber = nullptr;
    void* const gm = ue_wrap::world_singleton::Gamemode();
    if (gm) ReadAt(gm, L"birber", birber);
    UE_LOGI("[BLACKFOG] census %s on the %s: gm=%p birber=%p noBirb=%s live birber_C=%d", when, host ? "host" : "client", gm, birber,
            read ? (noBirb ? "set" : "clear") : failed, Live(L"birber_C"));
}

// This peer's world is up and past its join (the host: with a client's world ready, unless the drill is the mid-join one).
bool WorldUp(coop::net::Session& s, bool host) {
    if (OI::Backlog() != 0 || !coop::players::Registry::Get().Local()) return false;
    if (host) {
        if (DrillMode() == Mode::MidJoin) return true;
        for (int slot = 1; slot < coop::net::kMaxPeers; ++slot)
            if (s.IsSlotWorldReady(slot)) return true;
        return false;
    }
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

enum class Ph { Arrive, Fire, HostFog, AwaitClient, HostEnd, AwaitClientEnd, ClientWait, ClientFog, ClientEnd, ClientGone, Done };
Ph g_ph = Ph::Arrive;
uint64_t g_phaseAt = 0, g_nextRead = 0, g_nextMark = 0;
int g_hostFogs = 0;
bool g_hostHadFog = false;
// The eyes are counted at the owner lane's own events: an eye this peer's game made, at its begin play (EyesBegun), and
// an eye of the host's, at the mirror made here from its announce (MirrorsMade).
uint32_t g_owned0 = 0;    // the lane's begun count when this peer's watch of the fog began
uint32_t g_mirrors0 = 0;  // CLIENT: the lane's mirrors made when the host's fog was first read
int g_hostEyes = 0;       // the eyes the host's game began in its fog's life (the client reads the host's mark)

uint32_t OwnEyes() { return coop::owner_entity_sync::EyesBegun() - g_owned0; }

void Go(Ph p) {
    g_ph = p;
    g_phaseAt = Now();
}

void Say(Outcome o, const char* what) {
    coop::rig_verdict::Say(kTag, o, "%s", what);
    g_ph = Ph::Done;
}

// The client's end: its copy is gone, so the fade's last step has run. FAIL names what it left.
void ClientVerdict() {
    Census("judge", false);
    bool noBirb = true;
    char failed[96] = {};
    if (!ReadNoBirb(noBirb, failed)) {
        char b[160];
        std::snprintf(b, sizeof(b), "I the client could not read %s", failed);
        PS::Mark("bf_cend", b);
    } else if (noBirb) {
        PS::Mark("bf_cend", "F the client's black fog is gone and birber->noBirb is still set");
    } else if (OwnEyes() != 0) {
        char b[120];
        std::snprintf(b, sizeof(b), "F the client's own black fog made eyes: %u began here", OwnEyes());
        PS::Mark("bf_cend", b);
    } else if (g_hostEyes > 0 && coop::owner_entity_sync::MirrorsMade() == g_mirrors0) {
        char b[120];
        std::snprintf(b, sizeof(b), "F the host's black fog made %d eyes and the client showed none of them", g_hostEyes);
        PS::Mark("bf_cend", b);
    } else {
        UE_LOGI("[BLACKFOG] client: the copy is gone, noBirb clear, no eyes of its own; %u of the host's eyes shown",
                coop::owner_entity_sync::MirrorsMade() - g_mirrors0);
        PS::Mark("bf_cend", "P");
    }
    g_ph = Ph::Done;
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (DrillMode() == Mode::Off || g_ph == Ph::Done || !session || !session->running() || !session->connected()) return;
    const bool host = session->role() == coop::net::Role::Host;
    std::string text;

    if (g_ph == Ph::Arrive) {
        if (!WorldUp(*session, host)) return;
        if (!PS::Begin(kTag)) { g_ph = Ph::Done; return; }   // says its own INVALID line
        UE_LOGI("[BLACKFOG] armed on the %s (%s)", host ? "host" : "client", DrillMode() == Mode::MidJoin ? "midjoin" : "on");
        Census("arm", host);
        Go(host ? Ph::Fire : Ph::ClientWait);
        return;
    }
    if (host && Now() - g_phaseAt > kBoundMs) { Say(Outcome::Invalid, "no event within the bound"); return; }
    if (Now() < g_nextRead) return;
    g_nextRead = Now() + kReadEveryMs;
    const bool markDue = Now() >= g_nextMark;
    if (markDue) g_nextMark = Now() + kMarkEveryMs;

    switch (g_ph) {
    case Ph::Fire: {
        if (DrillMode() == Mode::On && !PS::Peek("bf_up", text)) return;   // the client's world is up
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
        g_owned0 = coop::owner_entity_sync::EyesBegun();
        PS::Mark("bf_host", std::to_string(g_hostFogs));
        UE_LOGI("[BLACKFOG] host: %d black fog(s) stand; waiting for the client's", g_hostFogs);
        Go(Ph::AwaitClient);
        return;
    case Ph::AwaitClient:
        if (markDue) PS::Mark("bf_host", std::to_string(g_hostFogs));   // a client that joins later reads only a newer mark
        if (PS::Peek("bf_client", text)) {   // the client's own count, read equal to the host's
            UE_LOGI("[BLACKFOG] host: the client holds %d black fog(s), the host's %d; waiting for the host's to end",
                    std::atoi(text.c_str()), g_hostFogs);
            Go(Ph::HostEnd);
            return;
        }
        // The host's fog ended and no mark of the client's holding one: its copy is made from the host's start edge.
        if (g_hostHadFog && Live(L"blackFog_C") == 0) Say(Outcome::Fail, "the host's black fog ended and the client never held one");
        return;
    case Ph::HostEnd:
        if (Live(L"blackFog_C") != 0) return;
        g_hostEyes = static_cast<int>(OwnEyes());
        PS::Mark("bf_end", std::to_string(g_hostEyes));
        UE_LOGI("[BLACKFOG] host: the host's black fog ended, having made %d eyes; waiting for the client's end", g_hostEyes);
        Go(Ph::AwaitClientEnd);
        return;
    case Ph::AwaitClientEnd:
        if (!PS::Peek("bf_cend", text)) return;
        Census("judge", true);
        if (text.empty() || text[0] == 'P') Say(Outcome::Pass, "the client held the host's black fog and ended it through its own fade");
        else if (text[0] == 'F') Say(Outcome::Fail, text.c_str() + (text.size() > 2 ? 2 : 0));
        else Say(Outcome::Invalid, text.c_str() + (text.size() > 2 ? 2 : 0));
        return;
    case Ph::ClientWait:
        // Marked until the host's answer is read: a peer that began later reads only a mark written after its own start.
        PS::Mark("bf_up");
        if (!PS::Peek("bf_host", text)) return;
        g_hostFogs = std::atoi(text.c_str());
        g_owned0 = coop::owner_entity_sync::EyesBegun();
        g_mirrors0 = coop::owner_entity_sync::MirrorsMade();
        Go(Ph::ClientFog);
        return;
    case Ph::ClientFog:
        if (Live(L"blackFog_C") != g_hostFogs) return;
        PS::Mark("bf_client", std::to_string(Live(L"blackFog_C")));
        UE_LOGI("[BLACKFOG] client: holds %d black fog(s), as the host's", g_hostFogs);
        Go(Ph::ClientEnd);
        return;
    case Ph::ClientEnd:   // this copy's own eyes are refused; the host's come as mirrors
        if (!PS::Peek("bf_end", text)) return;   // the host's fog is gone: this copy follows through its own fade
        g_hostEyes = std::atoi(text.c_str());
        Go(Ph::ClientGone);
        return;
    case Ph::ClientGone:
        if (Live(L"blackFog_C") != 0) return;
        ClientVerdict();
        return;
    default:
        return;
    }
}

}  // namespace coop::dev::blackfog_probe
