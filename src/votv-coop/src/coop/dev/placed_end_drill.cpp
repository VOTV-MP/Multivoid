// coop/dev/placed_end_drill.cpp -- see coop/dev/placed_end_drill.h.

#include "coop/dev/placed_end_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/container_fixture.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_packs.h"
#include "coop/element/registry.h"  // LivePropActor
#include "coop/net/session.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster.h"
#include "coop/props/container_birth.h"
#include "coop/props/container_contents_sync.h"
#include "coop/props/placed_end_wait.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_fresh_spawn.h"  // PropSetKeyFn
#include "coop/props/prop_lifecycle.h"    // ClientDestroyWindowOpen
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::placed_end_drill {
namespace {

namespace CF = coop::dev::container_fixture;
namespace DM = coop::dev::drill_marker;
namespace DP = coop::dev::drill_packs;
namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
namespace RV = coop::rig_verdict;
namespace pdi = coop::prop_drop_intent;
namespace pew = coop::props::placed_end_wait;

constexpr uint64_t kBoundMs = 60000;   // a step that ends on no event is INVALID after this
constexpr int kItems = 2;
constexpr float kAheadCm = 100.f;      // the backpack before the client's puppet
constexpr float kDropCm = 30.f;

// A marker's token: the word in the top byte, its value (an element id) below it.
enum HostWord : uint32_t { kFixture = 1, kGone, kPing };
enum ClientWord : uint32_t { kReady = 1, kBound, kAlive, kDead, kUnmet };

enum class Host { Start, Fill, Element, Taken, Exchange, Contents, Done };
enum class Guest { Start, Copy, Gone, Intent, Fill, Bound, Ping, Answer, Done };
Host g_host = Host::Start;
Guest g_guest = Guest::Start;
uint64_t g_at = 0;
uint32_t g_read = 0;       // this drill's markers consumed
uint32_t g_eid = 0;        // CLIENT: the host's backpack
uint32_t g_expired0 = 0;   // HOST: the contents waits given up before the first placing
uint32_t g_met0 = 0;       // CLIENT: the wait's count before the first placing
uint32_t g_intents0 = 0;   // CLIENT: the drops sent before the first placing
bool g_enabled = false;
ue_wrap::CachedObjRef g_prop;   // HOST: the backpack, then the prop judged. CLIENT: the placing that stands
std::wstring g_key;
void* g_cls = nullptr;     // CLIENT: what a placing spawns, and where
ue_wrap::FVector g_loc{}, g_scale{};
ue_wrap::FRotator g_rot{};

uint64_t Now() { return ::GetTickCount64(); }

bool On() {
    static const bool on = coop::config::ResolveFlag(::coop::config_registry::rows::placed_end_drill);
    return on;
}

void Go(Host s) { g_host = s; g_at = Now(); }
void Go(Guest s) { g_guest = s; g_at = Now(); }

void Verdict(RV::Outcome o, const char* why) {
    RV::Say("placed_end", o, "%s", why);
    g_host = Host::Done;
    g_guest = Guest::Done;
}

void Invalid(const char* why) { Verdict(RV::Outcome::Invalid, why); }

void Late(const char* why) {
    if (Now() - g_at > kBoundMs) Invalid(why);
}

// The next marker of this drill, in arrival order.
bool Heard(uint32_t& word, uint32_t& value) {
    if (DM::Count(DM::Tag::kPlacedEnd) == g_read) return false;
    const uint32_t token = DM::TokenAt(DM::Tag::kPlacedEnd, g_read++);
    word = token >> 24;
    value = token & 0xFFFFFFu;
    return true;
}

void Tell(coop::net::Session& s, uint32_t word, uint32_t value = 0) {
    DM::Send(s, DM::Tag::kPlacedEnd, (word << 24) | value);
}

bool Keyed(const std::wstring& key) { return !key.empty() && key != L"None"; }

// HOST: exactly one prop may stand under the key, and it is the client's second placing.
void Judge(uint32_t eid) {
    int live = 0;
    void* found = nullptr;
    DP::ForEachPack([&](void* obj) {
        if (ue_wrap::prop::GetInteractableKeyString(obj) != g_key) return;
        ++live;
        found = obj;
    });
    char why[120];
    if (live != 1) {
        std::snprintf(why, sizeof(why), "%d live props stand under the key, expected one", live);
        return Verdict(RV::Outcome::Fail, why);
    }
    if (DP::EidOf(found) != eid) {
        std::snprintf(why, sizeof(why), "the prop under the key is element %u, the client's is %u", DP::EidOf(found), eid);
        return Verdict(RV::Outcome::Fail, why);
    }
    g_prop.Set(found);
    Go(Host::Contents);
}

void HostTick(coop::net::Session& s) {
    uint32_t word = 0, value = 0;
    switch (g_host) {
    case Host::Start: {
        if (!s.IsSlotWorldReady(1) || !coop::prop_snapshot::IsBracketClosed(1) || coop::join_window_baseline::IsLateWindowOpen(1)) {
            g_at = Now();
            return;
        }
        void* const puppet = coop::puppet_drive::Puppet(1).GetActor();
        ue_wrap::FVector at{};
        if (!puppet || !R::IsLive(puppet) || !E::TryGetActorLocation(puppet, at)) return Late("the client's player stands nowhere here");
        if (!Heard(word, value)) return Late("the client never said it is ready");
        const ue_wrap::FVector fwd = E::GetActorForwardVector(puppet);
        void* pack = nullptr;
        if (CF::Spawn(DP::kPackPath, {at.X + fwd.X * kAheadCm, at.Y + fwd.Y * kAheadCm, at.Z + kDropCm}, pack) != CF::Spawned::Ok)
            return Invalid("the backpack did not spawn as a container");
        g_prop.Set(pack);
        g_expired0 = coop::props::container_birth::EndedExpired();
        return Go(Host::Fill);
    }
    case Host::Fill: {
        void* const pack = g_prop.Get();
        if (!pack) return Invalid("the backpack died before it was filled");
        if (!CF::SlotBound(pack)) return Late("the backpack never bound its contents slot");
        if (CF::Fill(pack, R::FindClass(DP::kDriveClass), kItems) != kItems) return Invalid("the backpack did not take the two drives");
        return Go(Host::Element);
    }
    case Host::Element: {
        void* const pack = g_prop.Get();
        if (!pack) return Invalid("the backpack died before it had an element");
        const uint32_t eid = DP::EidOf(pack);
        g_key = ue_wrap::prop::GetInteractableKeyString(pack);
        if (!eid || !Keyed(g_key)) return Late("the backpack never had an element id and a key");
        UE_LOGI("[PLACED-END] host: a backpack with two drives beside the client, eid=%u key '%ls'", eid, g_key.c_str());
        Tell(s, kFixture, eid);
        return Go(Host::Taken);
    }
    case Host::Taken:
        if (g_prop.Alive()) return Late("the client's take never reached the host's backpack");
        Tell(s, kGone);
        return Go(Host::Exchange);
    case Host::Exchange:
        if (!Heard(word, value)) return Late("the client's placings never came to an end");
        if (word == kBound) {
            Tell(s, kPing);
            g_at = Now();
            return;
        }
        if (word == kUnmet) return Invalid("the spawn never met the wait");
        if (word == kDead) return Verdict(RV::Outcome::Fail, "the second placing was destroyed on the client");
        if (word != kAlive) return Invalid("the client's marker came out of turn");
        return Judge(value);
    case Host::Contents: {
        void* const prop = g_prop.Get();
        if (!prop) return Verdict(RV::Outcome::Fail, "the second placing is gone from the host");
        size_t n = 0;
        uint64_t digest = 0;
        const bool read = CF::Contents(prop, &n, &digest);
        if (read && n == static_cast<size_t>(kItems))
            return Verdict(RV::Outcome::Pass, "one prop under the key, the client's element, both drives in it");
        // The client's contents were sent before its last marker: a wait that ended has had all it gets, and one that ended
        // by its deadline says nothing of the fix.
        if (coop::props::container_birth::EndedExpired() != g_expired0)
            return Invalid("the host stopped waiting for the second placing's contents before they came");
        if (!coop::props::container_birth::WaitKept(prop)) {
            char why[96];
            std::snprintf(why, sizeof(why), "the second placing holds %d of two drives on the host (-1 = unread)",
                          read ? static_cast<int>(n) : -1);
            return Verdict(RV::Outcome::Fail, why);
        }
        return Late("the second placing's contents never landed on the host");
    }
    default:
        return;
    }
}

// CLIENT: the birth the game's own place makes, a deferred spawn with the key written before it finishes.
void* Place() {
    void* const setKey = coop::prop_fresh_spawn::PropSetKeyFn();
    void* const actor = setKey ? E::BeginDeferredSpawn(g_cls, g_loc, g_rot, 1, &g_scale) : nullptr;
    if (!actor) return nullptr;
    const R::FName key = ue_wrap::fname_utils::StringToFName(g_key);
    ue_wrap::ParamFrame f(setKey);
    if (!f.SetRaw(L"Key", &key, sizeof(key)) || !ue_wrap::Call(actor, f)) return nullptr;
    return E::FinishDeferredSpawn(actor, g_loc, g_rot, &g_scale) ? actor : nullptr;
}

// CLIENT: the end of the exchange, said to the host: whether the second placing stands, and under which element.
void Report(coop::net::Session& s, void* prop) {
    const uint32_t met = pew::dev::Met() - g_met0;
    UE_LOGI("[PLACED-END] client: the second placing %s, %u spawn(s) met the wait", prop ? "stands" : "is destroyed", met);
    if (!met) Tell(s, kUnmet);
    else if (!prop) Tell(s, kDead);
    else Tell(s, kAlive, DP::EidOf(prop));
    Go(Guest::Done);
}

void ClientTick(coop::net::Session& s) {
    uint32_t word = 0, value = 0;
    void* const prop = g_prop.Get();
    // From the second placing on, its death is the end of the exchange.
    if (g_guest >= Guest::Fill && g_guest <= Guest::Answer && !prop) return Report(s, nullptr);
    switch (g_guest) {
    case Guest::Start:
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        Tell(s, kReady);
        return Go(Guest::Copy);
    case Guest::Copy: {
        if (!g_eid) {
            if (!Heard(word, value)) return Late("the host never named its backpack");
            if (word != kFixture) return Invalid("the host's marker came out of turn");
            g_eid = value;
        }
        void* const copy = coop::element::LivePropActor(g_eid);
        size_t n = 0;
        uint64_t digest = 0;
        if (!copy || !CF::Contents(copy, &n, &digest) || n != static_cast<size_t>(kItems))
            return Late("the backpack's copy with its two drives never stood here");
        if (coop::prop_lifecycle::ClientDestroyWindowOpen()) return Late("the destroy window never closed");
        g_cls = R::ClassOf(copy);
        g_key = ue_wrap::prop::GetInteractableKeyString(copy);
        g_scale = E::GetActorScale3D(copy);
        if (!Keyed(g_key) || !E::TryGetActorLocation(copy, g_loc) || !E::TryGetActorRotation(copy, g_rot))
            return Invalid("the copy's key or place did not read");
        if (!E::DestroyActor(copy)) return Invalid("the take of the copy did not run");
        UE_LOGI("[PLACED-END] client: took the backpack, eid=%u key '%ls'", g_eid, g_key.c_str());
        return Go(Guest::Gone);
    }
    case Guest::Gone: {
        if (pdi::DropWouldBeSuppressed()) return Late("a placing would not be sent: the drop window never closed");
        if (!Heard(word, value)) return Late("the host's backpack never went");
        if (word != kGone) return Invalid("the host's marker came out of turn");
        g_met0 = pew::dev::Met();
        g_intents0 = pdi::dev::IntentsSent();
        void* const first = Place();
        if (!first) return Invalid("the first placing did not spawn");
        g_prop.Set(first);
        return Go(Guest::Intent);
    }
    case Guest::Intent: {
        if (pdi::dev::IntentsSent() == g_intents0) return Late("the first placing was never sent as a drop");
        if (!prop) return Invalid("the first placing died before it was taken back");
        if (DP::EidOf(prop)) return Invalid("the host answered before the take back");
        if (!E::DestroyActor(prop)) return Invalid("the take back of the first placing did not run");
        void* const second = Place();
        if (!second) return Invalid("the second placing did not spawn");
        g_prop.Set(second);
        UE_LOGI("[PLACED-END] client: took the first placing back and placed it again");
        return Go(Guest::Fill);
    }
    case Guest::Fill:
        if (!CF::SlotBound(prop)) return Late("the second placing never bound its contents slot");
        if (CF::Fill(prop, R::FindClass(DP::kDriveClass), kItems) != kItems)
            return Invalid("the second placing did not take the two drives");
        return Go(Guest::Bound);
    case Guest::Bound: {
        const uint32_t eid = DP::EidOf(prop);
        if (!eid || !coop::props::container_contents_sync::SentBaselineCurrent(eid, prop))
            return Late("the second placing never had an element id with its two drives sent");
        Tell(s, kBound);
        return Go(Guest::Ping);
    }
    case Guest::Ping:
        if (!Heard(word, value)) return Late("the host never answered the marker");
        if (word != kPing) return Invalid("the host's marker came out of turn");
        return Go(Guest::Answer);
    case Guest::Answer:   // a tick after the host's marker: all it sent before it has been handled
        return Report(s, prop);
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    if (!g_enabled) {
        g_enabled = true;
        DM::Enable();
        g_read = DM::Count(DM::Tag::kPlacedEnd);
        g_at = Now();
    }
    if (coop::roster::LocalIsHost()) HostTick(*session);
    else ClientTick(*session);
}

void OnDisconnect() {
    if (!On()) return;
    g_enabled = false;
    g_host = Host::Start;
    g_guest = Guest::Start;
    g_eid = 0;
    g_prop.Reset();
    g_key.clear();
    g_cls = nullptr;
}

}  // namespace coop::dev::placed_end_drill
