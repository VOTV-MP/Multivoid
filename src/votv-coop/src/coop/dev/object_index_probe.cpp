// coop/dev/object_index_probe.cpp -- see coop/dev/object_index_probe.h.
//
// One peer judges itself. Armed at its world-ready (the host: its world is settled and the index has no backlog; the client: it
// announced ClientWorldReady), the probe adds a listener with class callbacks to the object index, which the scan hub already
// holds one of. It counts what it hears:
//   at the add     the classes the index lists now, handed over once in the add call (the replay a late listener is owed);
//   after the add  the classes that appear live, each checked against the hub the moment the probe hears it. The hub's listener
//                  was added first and is called first, so a class the hub knows by then reached the hub through the same event.
// It ends when the peer is joined (the host: a client's world is ready; the client: its join cover is down).

#include "coop/dev/object_index_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/object_scan_hub.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace coop::dev::object_index_probe {
namespace {

namespace OI = ue_wrap::object_index;
namespace SH = coop::element::scan_hub;
using coop::rig_verdict::Outcome;

// The verdict:
//   FAIL     at once when it is known: the add gave fewer than kMinMet classes (said right after the add), or a live class the
//            hub never took ("the hub took no birth of a class that appeared after the probe's add"); at the end, the hub
//            heard no birth since the add.
//   PASS     at the end: at least kMinMet classes met at the add, at least one live appearance, every one known to the hub, and
//            the hub's births rose since the add (it was not unhooked).
//   INVALID  the hub held no class at the add, or no class appeared live before the end: nothing was measured. A time bound only
//            says this.
// Red arm: object_index_single_slot=1 makes a later class listener replace every earlier one's class callbacks (the one-slot
// defect C13 names), so the hub's classification stops at the add and the first live class it never took ends in FAIL.
constexpr size_t   kMinMet  = 1000;    // the seed lists about 4,600 classes; a replay of fewer is broken
constexpr uint64_t kBoundMs = 900000;   // a phase that ends on no event says INVALID after this; never a pass or a fail

uint64_t Now() { return ::GetTickCount64(); }

bool On() {
    static const bool on = ::coop::config::ResolveEnum(::coop::config_registry::rows::object_index_probe) == "classes";
    return on;
}

enum class Ph { Arrive, Counting, Done };
Ph       g_ph = Ph::Arrive;
uint64_t g_armedAt = 0;
bool     g_adding = false;       // the add call is running: what the probe hears is the replay
bool     g_sawBusy = false;      // the client's join cover has been up since its session began
size_t   g_met = 0, g_live = 0, g_gone = 0, g_unknown = 0;
size_t   g_hubClassesAtAdd = 0;
uint64_t g_hubBirthsAtAdd = 0;
void*    g_unknownClass = nullptr;

void OnAppeared(void*, void* cls, void*) {
    if (g_adding) { ++g_met; return; }
    ++g_live;
    if (!SH::DebugClassKnown(cls)) {
        if (g_unknown == 0) g_unknownClass = cls;
        ++g_unknown;
    }
}
void OnGone(void*, void*) {
    if (!g_adding) ++g_gone;
}

const OI::Listener kListener{nullptr, nullptr, nullptr, &OnAppeared, &OnGone};

void Say(bool host, Outcome o, const char* what) {
    coop::rig_verdict::Say(host ? "oiprobe-host" : "oiprobe-client", o,
                           "%s (met %zu classes at the add, %zu appeared live, %zu gone, %zu unknown to the hub; hub classes %zu -> %zu, "
                           "hub births heard +%llu)",
                           what, g_met, g_live, g_gone, g_unknown, g_hubClassesAtAdd, SH::DebugClassifiedClasses(),
                           static_cast<unsigned long long>(SH::DebugBirthsHeard() - g_hubBirthsAtAdd));
    g_ph = Ph::Done;
    OI::RemoveListener(kListener);   // the verdict is out: the probe stops listening and the red knob is put back
    OI::DebugSetSingleSlot(false);
}

bool WorldUp(bool host) {
    if (!coop::players::Registry::Get().Local()) return false;
    return host ? OI::Backlog() == 0 : coop::net_pump::HasAnnouncedWorldReady();
}

bool Joined(coop::net::Session& s, bool host) {
    if (host) {
        for (int slot = 1; slot < coop::net::kMaxPeers; ++slot)
            if (s.IsSlotWorldReady(slot)) return true;
        return false;
    }
    return g_sawBusy && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!On() || g_ph == Ph::Done || !session || !session->running() || !session->connected()) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (!host && coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle) g_sawBusy = true;

    if (g_ph == Ph::Arrive) {
        if (!WorldUp(host)) return;
        g_hubClassesAtAdd = SH::DebugClassifiedClasses();
        g_hubBirthsAtAdd = SH::DebugBirthsHeard();
        if (g_hubClassesAtAdd == 0) { Say(host, Outcome::Invalid, "the hub held no class at the add"); return; }
        OI::DebugSetSingleSlot(::coop::config::ResolveFlag(::coop::config_registry::rows::object_index_single_slot));
        g_adding = true;
        const bool added = OI::AddListener(kListener);
        g_adding = false;
        if (!added) { Say(host, Outcome::Invalid, "the index refused the probe's listener"); return; }
        if (g_met < kMinMet) { Say(host, Outcome::Fail, "the add gave fewer classes than the index lists"); return; }
        g_armedAt = Now();
        g_ph = Ph::Counting;
        UE_LOGI("[OIPROBE] armed on the %s: met %zu classes at the add; hub holds %zu classes, heard %llu births", host ? "host" : "client",
                g_met, g_hubClassesAtAdd, static_cast<unsigned long long>(g_hubBirthsAtAdd));
        return;
    }

    if (g_unknown > 0) {
        UE_LOGI("[OIPROBE] a class (%p) appeared after the add and the hub does not hold it", g_unknownClass);
        Say(host, Outcome::Fail, "the hub took no birth of a class that appeared after the probe's add");
        return;
    }
    if (Joined(*session, host)) {
        if (SH::DebugBirthsHeard() == g_hubBirthsAtAdd) Say(host, Outcome::Fail, "the hub heard no birth after the probe's add");
        else if (g_live == 0) Say(host, Outcome::Invalid, "no class appeared between the add and the join");
        else Say(host, Outcome::Pass, "the second listener met every class and the hub kept classifying");
        return;
    }
    if (Now() - g_armedAt > kBoundMs) Say(host, Outcome::Invalid, "the join did not come within the bound");
}

}  // namespace coop::dev::object_index_probe
