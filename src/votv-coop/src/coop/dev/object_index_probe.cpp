// coop/dev/object_index_probe.cpp -- see coop/dev/object_index_probe.h.
//
// One peer judges itself. Armed at its world-ready (the host: its world is settled and the index has no backlog; the client: it
// announced ClientWorldReady), the probe adds a listener with class callbacks to the object index, which the scan hub already
// holds one of. Then it CAUSES the event it measures: it takes the first row of the game's prop catalog whose own class has no
// instance yet and spawns one beside the local player, which loads the class and makes it appear. It counts what it hears:
//   at the add     the classes the index lists now, handed over once in the add call (the replay a late listener is owed);
//   after the add  the classes that appear live, each checked against the hub the moment the probe hears it. The hub's listener
//                  was added first and is called first, so a class the hub knows by then reached the hub through the same event.
// It ends on the picked class's appearance (or on a live class the hub never took). The client says its verdict in the lobby chat;
// the host keeps its own line until it has read the client's word, so both lines are in the logs before a rig stops on either.

#include "coop/dev/object_index_probe.h"

#include "coop/cheats/item_catalog.h"
#include "coop/cheats/item_spawn.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_chat.h"
#include "coop/element/object_scan_hub.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"

#include <vector>
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>

namespace coop::dev::object_index_probe {
namespace {

namespace OI = ue_wrap::object_index;
namespace SH = coop::element::scan_hub;
namespace IC = coop::cheats::item_catalog;
namespace IS = coop::cheats::item_spawn;
namespace DC = coop::dev::drill_chat;
namespace R  = ue_wrap::reflection;
using coop::rig_verdict::Outcome;

// The verdict, decided on events:
//   FAIL     at once when it is known: the add gave fewer than kMinMet classes (said right after the add), a live class the hub
//            never took ("the hub took no birth of a class that appeared after the probe's add"), or the picked class heard
//            with no birth reaching the hub.
//   PASS     the probe heard the picked class appear, the hub knows it, and the hub's births rose since the add.
//   INVALID  nothing was measured: the hub held no class at the add, no catalog row was without an instance, the spawn failed, or
//            the picked class never appeared within the bound. A time bound only says this.
// Red arm: object_index_single_slot=1 makes a later class listener replace every earlier one's class callbacks (the one-slot
// defect C13 names), so the hub's classification stops at the add and the picked class it never took ends in FAIL.
constexpr size_t   kMinMet  = 1000;    // the seed lists about 4,600 classes; a replay of fewer is broken
constexpr int      kPerTick = 24;      // catalog rows tried per tick (a row with no class of its own costs one failed load, once)
constexpr uint64_t kBoundMs = 300000;  // a phase that ends on no event says INVALID after this; never a pass or a fail
constexpr uint64_t kClientWaitMs = 180000;   // the host's wait for the client's word after its own decision
constexpr const char* kWord = "oiprobe-done ";   // the client's chat line, then PASS, FAIL or INVALID

uint64_t Now() { return ::GetTickCount64(); }

bool On() {
    static const bool on = ::coop::config::ResolveEnum(::coop::config_registry::rows::object_index_probe) == "classes";
    return on;
}

enum class Ph { Arrive, Pick, Counting, Hold, Done };
Ph       g_ph = Ph::Arrive;
uint64_t g_startAt = 0, g_armedAt = 0, g_holdAt = 0;
bool     g_started = false;
bool     g_adding = false;       // the add call is running: what the probe hears is the replay
size_t   g_met = 0, g_live = 0, g_gone = 0, g_unknown = 0;
size_t   g_hubClassesAtAdd = 0, g_cursor = 0;
uint64_t g_hubBirthsAtAdd = 0;
void*    g_unknownClass = nullptr;
std::wstring g_expect;           // the class the picked row names; empty until a row is tried
std::string  g_pickRow;
bool     g_pickHeard = false, g_pickKnown = false;
Outcome  g_outcome = Outcome::Invalid;   // the host's own decision, kept while it waits for the client's word
char     g_text[384] = {};

const char* Word(Outcome o) { return o == Outcome::Pass ? "PASS" : o == Outcome::Fail ? "FAIL" : "INVALID"; }

void OnAppeared(void*, void* cls, void*) {
    if (g_adding) { ++g_met; return; }
    ++g_live;
    const bool known = SH::DebugClassKnown(cls);
    if (!known) {
        if (g_unknown == 0) g_unknownClass = cls;
        ++g_unknown;
    }
    if (!g_expect.empty() && !g_pickHeard && ::_wcsicmp(R::ToString(R::NameOf(cls)).c_str(), g_expect.c_str()) == 0) {
        g_pickHeard = true;
        g_pickKnown = known;
    }
}
void OnGone(void*, void*) {
    if (!g_adding) ++g_gone;
}

const OI::Listener kListener{nullptr, nullptr, nullptr, &OnAppeared, &OnGone};

void Emit(bool host, Outcome o, const char* text) {
    coop::rig_verdict::Say(host ? "oiprobe-host" : "oiprobe-client", o, "%s", text);
    g_ph = Ph::Done;
}

// The peer's decision: the listener is taken back, the red knob put back, and the line composed with the counters as they stand.
// The client says it and tells the host in the chat; the host holds its line for the client's word.
void Decide(bool host, Outcome o, const char* what) {
    std::snprintf(g_text, sizeof(g_text),
                  "%s (met %zu classes at the add, %zu appeared live, %zu gone, %zu unknown to the hub; picked row '%s': heard %d, hub "
                  "knew %d; hub classes %zu -> %zu, hub births heard +%llu)",
                  what, g_met, g_live, g_gone, g_unknown, g_pickRow.c_str(), g_pickHeard ? 1 : 0, g_pickKnown ? 1 : 0,
                  g_hubClassesAtAdd, SH::DebugClassifiedClasses(),
                  static_cast<unsigned long long>(SH::DebugBirthsHeard() - g_hubBirthsAtAdd));
    g_outcome = o;
    OI::RemoveListener(kListener);
    OI::DebugSetSingleSlot(false);
    if (host) {
        g_ph = Ph::Hold;
        g_holdAt = Now();
        return;
    }
    Emit(false, o, g_text);
    DC::Say(std::string(kWord) + Word(o));
}

bool WorldUp(bool host) {
    if (!coop::players::Registry::Get().Local()) return false;
    return host ? OI::Backlog() == 0 : coop::net_pump::HasAnnouncedWorldReady();
}

size_t Instances(void* cls) {
    return OI::ForEachInstance(cls, [](void*, void*, int32_t) {}, nullptr);
}

// One slice of the catalog scan: the first row whose own class (prop_<row>_C) has no instance yet and loads, spawned once beside
// the local player. A row with no class of its own, or whose class lives already, is passed over.
void PickSlice(bool host) {
    const auto names = IC::Names();
    if (!names) { Decide(host, Outcome::Invalid, "the item catalog lost its list"); return; }
    for (int i = 0; i < kPerTick && g_cursor < names->size(); ++i) {
        const std::string& row = (*names)[g_cursor++];
        const std::wstring own = L"prop_" + std::wstring(row.begin(), row.end()) + L"_C";
        void* const have = OI::ClassByName(own.c_str());
        if (have && Instances(have) > 0) continue;
        g_expect = own;
        std::wstring got;
        if (!IS::SpawnClassName(row, got) || ::_wcsicmp(got.c_str(), own.c_str()) != 0) {
            g_expect.clear();
            continue;
        }
        g_expect = got;
        g_pickRow = row;
        std::vector<void*> made;
        const IS::Result r = IS::Spawn(row, 1, 0, false, made);
        if (r != IS::Result::Ok || made.empty()) { Decide(host, Outcome::Invalid, "the picked class's spawn made nothing"); return; }
        g_armedAt = Now();
        g_ph = Ph::Counting;
        UE_LOGI("[OIPROBE] spawned one '%s' (class %ls) after the add; waiting for its class to appear", row.c_str(), got.c_str());
        return;
    }
    if (g_cursor >= names->size()) Decide(host, Outcome::Invalid, "no catalog row was without an instance");
}

}  // namespace

void OnBoot() {
    if (!coop::config::ResolveFlag(::coop::config_registry::rows::index_share_off)) return;
    ue_wrap::game_thread::SetLoadShareOff();
    UE_LOGW("object_index: RED ARM index_share_off -- no dispatch takes the index's share inside a load");
}

void Tick(coop::net::Session* session) {
    if (!On() || g_ph == Ph::Done || !session || !session->running() || !session->connected()) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (!g_started) {
        g_started = true;
        g_startAt = Now();
        if (host) DC::SeenHas(kWord);   // the first read starts the chat history the client's word is found in
    }

    if (g_ph == Ph::Hold) {
        std::string rest;
        if (DC::PollDue() && DC::SeenRestOf(kWord, &rest)) {
            std::snprintf(g_text + std::strlen(g_text), sizeof(g_text) - std::strlen(g_text), " [the client said %s]", rest.c_str());
            Emit(true, g_outcome, g_text);
        } else if (Now() - g_holdAt > kClientWaitMs) {
            std::snprintf(g_text + std::strlen(g_text), sizeof(g_text) - std::strlen(g_text), " [the client's word did not come]");
            Emit(true, g_outcome == Outcome::Fail ? Outcome::Fail : Outcome::Invalid, g_text);
        }
        return;
    }

    if (g_ph == Ph::Arrive) {
        IC::RequestRefresh();
        if (!WorldUp(host) || !IC::Names()) {
            if (Now() - g_startAt > kBoundMs) Decide(host, Outcome::Invalid, "the world or the item catalog was not ready within the bound");
            return;
        }
        g_hubClassesAtAdd = SH::DebugClassifiedClasses();
        g_hubBirthsAtAdd = SH::DebugBirthsHeard();
        if (g_hubClassesAtAdd == 0) { Decide(host, Outcome::Invalid, "the hub held no class at the add"); return; }
        OI::DebugSetSingleSlot(::coop::config::ResolveFlag(::coop::config_registry::rows::object_index_single_slot));
        g_adding = true;
        const bool added = OI::AddListener(kListener);
        g_adding = false;
        if (!added) { Decide(host, Outcome::Invalid, "the index refused the probe's listener"); return; }
        if (g_met < kMinMet) { Decide(host, Outcome::Fail, "the add gave fewer classes than the index lists"); return; }
        g_ph = Ph::Pick;
        UE_LOGI("[OIPROBE] armed on the %s: met %zu classes at the add; hub holds %zu classes, heard %llu births", host ? "host" : "client",
                g_met, g_hubClassesAtAdd, static_cast<unsigned long long>(g_hubBirthsAtAdd));
        return;
    }

    if (g_ph == Ph::Pick) {
        PickSlice(host);
        return;
    }

    if (g_unknown > 0) {
        UE_LOGI("[OIPROBE] a class (%p) appeared after the add and the hub does not hold it", g_unknownClass);
        Decide(host, Outcome::Fail, "the hub took no birth of a class that appeared after the probe's add");
        return;
    }
    if (g_pickHeard) {
        if (SH::DebugBirthsHeard() == g_hubBirthsAtAdd) Decide(host, Outcome::Fail, "the hub heard no birth after the probe's add");
        else Decide(host, Outcome::Pass, "the second listener heard the new class and the hub took it");
        return;
    }
    if (Now() - g_armedAt > kBoundMs) Decide(host, Outcome::Invalid, "the picked class did not appear within the bound");
}

}  // namespace coop::dev::object_index_probe
