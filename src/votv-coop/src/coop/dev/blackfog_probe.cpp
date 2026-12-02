// coop/dev/blackfog_probe.cpp -- [dev] the host rolls a black fog (the blackfog_drill row on both peers, with
// VOTVCOOP_CAN_DIR on both), for GitHub issue "Black fog (blackFog_C) the host rolls never reaches the client".
//
// Each step ends on an event, never a clock: the client's mark that its world is up, the host's fog standing, the client's
// fog standing, the host's fog gone, the client's copy gone. The host says the one verdict, `rig: VERDICT blackfog
// PASS|FAIL|INVALID`:
//   FAIL     at once when it is known: the host's fog ended and the client never held one; or the client's copy is gone and
//            birber->noBirb is still set, an ambience trigger's volume_2 is not back at 1, or the client's own copy made eyes.
//   PASS     the client held the host's fog and, once its copy was gone, noBirb and the ambience were restored (the copy's own
//            fade ran: a destroy from outside leaves them where the fade was).
//   INVALID  the event did not fire, a read could not be made, or a peer's mark never came: a time bound only says this.
// blackfog_drill=midjoin makes the host fire as soon as its world is up, so the client joins while the fog runs.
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
constexpr float kVolumeBack = 0.999f;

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

// What the fog's set() writes, read back: birber->noBirb, and the lowest volume_2 over the ambience triggers. False when a
// field does not read (the instrument is broken: INVALID, never a FAIL); `failed` then names the read that did not.
bool ReadAmbience(bool& noBirb, float& lowestVolume, int& triggers, char (&failed)[96]) {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* birber = nullptr;
    void* amb = nullptr;
    struct Arr { void** data; int32_t num; int32_t max; } list{};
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
    if (!ReadAt(gm, L"ambMaster", amb)) { std::snprintf(failed, sizeof(failed), "gamemode->ambMaster (no such field)"); return false; }
    if (!amb) { std::snprintf(failed, sizeof(failed), "gamemode->ambMaster (null)"); return false; }
    if (!ReadAt(amb, L"ambience_triggers", list)) {
        std::snprintf(failed, sizeof(failed), "ambMaster->ambience_triggers (no such field)");
        return false;
    }
    lowestVolume = 1.f;
    triggers = 0;
    for (int32_t i = 0; i < list.num && list.data; ++i) {
        float v = 1.f;
        if (!list.data[i]) { std::snprintf(failed, sizeof(failed), "ambience_triggers[%d] (null of %d)", i, list.num); return false; }
        if (!ReadAt(list.data[i], L"volume_2", v)) {
            std::snprintf(failed, sizeof(failed), "ambience_triggers[%d]->volume_2 (no such field)", i);
            return false;
        }
        if (v < lowestVolume) lowestVolume = v;
        ++triggers;
    }
    return true;
}

void* FirstLive(const wchar_t* cls) {
    void* found = nullptr;
    OI::DrainAll();
    if (void* c = OI::ClassByName(cls))
        OI::ForEachInstance(c, [](void* ctx, void* o, int32_t) {
            if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) *static_cast<void**>(ctx) = o;
        }, &found);
    return found;
}

// One line of what this peer's world holds of the ambience the fog's set() reaches: the gamemode's two fields (pointers, so
// a null and a stale one both show), the live masters and triggers by class, and the master found by class with its own
// ambience_triggers length. Said at the arm and at the judge on every peer.
void Census(const char* when, bool host) {
    void* const gm = ue_wrap::world_singleton::Gamemode();
    void* birber = nullptr;
    void* amb = nullptr;
    if (gm) {
        ReadAt(gm, L"birber", birber);
        ReadAt(gm, L"ambMaster", amb);
    }
    void* const master = FirstLive(L"ambienceMastter_C");
    struct Arr { void** data; int32_t num; int32_t max; } list{};
    const bool listRead = master && ReadAt(master, L"ambience_triggers", list);
    UE_LOGI("[BLACKFOG] census %s on the %s: gm=%p birber=%p ambMaster=%p live ambienceMastter_C=%d trigger_ambientSound_C=%d "
            "master-by-class=%p its ambience_triggers=%d",
            when, host ? "host" : "client", gm, birber, amb, Live(L"ambienceMastter_C"), Live(L"trigger_ambientSound_C"), master,
            listRead ? list.num : -1);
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
int g_eyerBase = 0, g_eyerPeak = 0;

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
    float lowest = 0.f;
    int triggers = 0;
    char failed[96] = {};
    if (!ReadAmbience(noBirb, lowest, triggers, failed)) {
        char b[160];
        std::snprintf(b, sizeof(b), "I the client could not read %s", failed);
        PS::Mark("bf_cend", b);
    } else if (noBirb) {
        PS::Mark("bf_cend", "F the client's black fog is gone and birber->noBirb is still set");
    } else if (lowest < kVolumeBack) {
        char b[160];
        std::snprintf(b, sizeof(b), "F the client's black fog is gone and an ambience trigger's volume_2 is %.2f of %d, not 1", lowest, triggers);
        PS::Mark("bf_cend", b);
    } else if (g_eyerPeak > g_eyerBase) {
        char b[120];
        std::snprintf(b, sizeof(b), "F the client's own black fog made eyes: %d eyer_C where %d stood", g_eyerPeak, g_eyerBase);
        PS::Mark("bf_cend", b);
    } else {
        UE_LOGI("[BLACKFOG] client: the copy is gone, noBirb clear, %d ambience trigger(s) at volume_2 %.2f, no eyes made", triggers, lowest);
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
        PS::Mark("bf_end", "1");
        UE_LOGI("[BLACKFOG] host: the host's black fog ended; waiting for the client's end");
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
        g_eyerBase = g_eyerPeak = Live(L"eyer_C");
        Go(Ph::ClientFog);
        return;
    case Ph::ClientFog:
        if (Live(L"blackFog_C") != g_hostFogs) return;
        PS::Mark("bf_client", std::to_string(Live(L"blackFog_C")));
        UE_LOGI("[BLACKFOG] client: holds %d black fog(s), as the host's", g_hostFogs);
        Go(Ph::ClientEnd);
        return;
    case Ph::ClientEnd:
        g_eyerPeak = (std::max)(g_eyerPeak, Live(L"eyer_C"));   // the host's eyes are not made here: this copy's own are refused
        if (!PS::Peek("bf_end", text)) return;   // the host's fog is gone: this copy follows through its own fade
        Go(Ph::ClientGone);
        return;
    case Ph::ClientGone:
        g_eyerPeak = (std::max)(g_eyerPeak, Live(L"eyer_C"));
        if (Live(L"blackFog_C") != 0) return;
        ClientVerdict();
        return;
    default:
        return;
    }
}

}  // namespace coop::dev::blackfog_probe
