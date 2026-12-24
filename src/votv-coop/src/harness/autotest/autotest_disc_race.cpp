// harness/autotest/autotest_disc_race.cpp -- TEST-ONLY: two peers put a disc into one slot inside one poll.
// Armed by the row disc_race_drill on BOTH peers (the peers' folder is VOTVCOOP_CAN_DIR). The host spawns the discs (the holder's
// and the claimant's) and the client takes the claimant's; both insert through the game's own insert verb as one `go` is said:
// the host's holder disc first, the client's after it. Whichever order the poll gives (the client's claim reaching the host while
// the host's slot is full, or the host's canonical reaching the client before its claim), the host's slot keeps its first disc
// and the client's disc comes back out of its slot through the game's eject.
//   race_box / race_laptop -- the contested slot is that of the server box of the lowest id, or the laptop's. The client decides, at the
//     canonical's landing after its eject: its slot holds the holder's disc (by key) and its own disc stands in the world, else
//     FAIL. The host decides at the birth of the claimant's disc in its own world, through the prop birth lane: its slot holds
//     the holder's disc, and the client reported the same slot key at its landing.
//   rejoin_same -- the client re-sends the claim for the disc it holds; the host must answer with the canonical and refuse
//     nothing, and the client must eject nothing.
// A run that meets no contest (an insert found the slot taken) is INVALID, said by the peer that saw it. Red arm: disc_swap_off on the
// client, whose landing writes the host's disc over its own: FAIL there, its disc stands nowhere. Verdicts: `rig: VERDICT
// disc-race-box|disc-race-laptop|disc-race-same PASS|FAIL|INVALID`.

#include "harness/autotest.h"
#include "disc_drills.h"   // co-located private header (src tree, not include/)
#include "harness/autotest/peer_signal.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/floppy_slot_sync.h"
#include "coop/interactables/server_farm.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/props/prop_key_index.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/floppy_disc.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/floppy_slot.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <atomic>
#include <string>
#include <vector>

namespace harness::autotest {
namespace {

namespace E = ue_wrap::engine;
namespace FD = ue_wrap::floppy_disc;
namespace FS = ue_wrap::floppy_slot;
namespace FSS = coop::floppy_slot_sync;
namespace PS = harness::autotest::peer_signal;
namespace R = ue_wrap::reflection;
namespace SB = ue_wrap::serverbox;
using coop::rig_verdict::Outcome;
using disc_drill::OnGameThread;

constexpr int kStepSec = 60;      // the bound on one step of the other peer's, or of an effect that must arrive
constexpr int kEventSec = 120;    // the bound on the case's own end: past it the drill could not measure, never a verdict

std::string g_tag = "disc-race";
FS::DeviceKind g_kind = FS::DeviceKind::ServerBox;
std::wstring g_claimantKey;       // the disc the client inserts
std::wstring g_holderKey;         // the disc the host inserts
void* g_device = nullptr;         // this peer's contested device; set before the callbacks below are armed
FSS::DeviceKey g_deviceKey{FS::DeviceKind::ServerBox, 0};  // and its name across peers

// HOST: the birth of the claimant's disc in this world, with what the host's slot held at that event.
std::atomic<bool> g_born{false};
std::wstring g_bornSlotKey;

// CLIENT: the landings of this device's canonicals that name the claimant's own disc (the host's answer to a claim for it),
// and the first landing that ended the contest, with the slot as it was at that event.
std::atomic<int> g_echoes{0};
std::atomic<bool> g_decided{false};
std::atomic<int> g_how{-1};
std::wstring g_landSlotKey;

std::string Arm() { return coop::config::ResolveEnum(coop::config_registry::rows::disc_race_drill); }

void Say(Outcome o, const char* what) { coop::rig_verdict::Say(g_tag.c_str(), o, "%s", what); }

std::string Narrow(const std::wstring& w) { return std::string(w.begin(), w.end()); }
std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

// The device this peer contests: the server box of the lowest id, the same on both peers, or the laptop. Game thread.
void* FindDevice() {
    FS::EnsureResolved(g_kind);
    FD::EnsureResolved();
    SB::EnsureResolved();
    ue_wrap::laptop::EnsureResolved();
    if (g_kind == FS::DeviceKind::Laptop) {
        g_deviceKey = {g_kind, FSS::kLaptopId};
        return ue_wrap::laptop::Instance();
    }
    std::vector<coop::server_farm::Box> boxes;
    coop::server_farm::Read(boxes);
    void* low = nullptr;
    for (const coop::server_farm::Box& b : boxes) {
        if (low && b.id >= g_deviceKey.id) continue;
        g_deviceKey = {g_kind, b.id};
        low = b.box;
    }
    return low;
}

// Whether the slot holds a disc. Game thread.
bool Occupied(void* device) {
    FS::Scalars st;
    return device && FS::ReadScalars(g_kind, device, st) && st.floppyType >= 0;
}

// The key of the disc the slot holds, empty for an empty slot. Game thread.
std::wstring SlotKey(void* device) {
    FS::Scalars st;
    FS::Content c;
    if (!device || !FS::ReadScalars(g_kind, device, st) || st.floppyType < 0 || !FS::ReadContent(g_kind, device, c)) return std::wstring();
    return FS::ObjectDataKey(c.objectData);
}

// The game's own insert, through the verb a player's hand reaches.
bool Insert(void* device, void* disc) {
    return g_kind == FS::DeviceKind::Laptop ? ue_wrap::laptop::CallInsertDisc(disc) : SB::CallProcessFloppy(device, disc);
}

std::wstring KeyOf(void* disc) { return disc ? ue_wrap::prop::GetKeyString(disc) : std::wstring(); }

// HOST: the claimant's disc was born here (the client's eject crossed): what the host's slot holds at this event.
void OnBirth(uint8_t /*slot*/, coop::prop_drop_intent::BirthSource /*source*/, const std::wstring& key, const std::wstring& /*cls*/,
             void* /*actor*/) {
    if (g_born.load(std::memory_order_acquire) || g_claimantKey.empty() || key != g_claimantKey) return;
    g_bornSlotKey = SlotKey(g_device);
    g_born.store(true, std::memory_order_release);
}

// CLIENT: a canonical entry of this device landed. The contest ended at the first landing that is not a plain echo of the claim.
void OnLanding(FSS::DeviceKey landed, FSS::dev::Landing how) {
    if (landed != g_deviceKey) return;
    const std::wstring key = SlotKey(g_device);
    if (how == FSS::dev::Landing::Landed && key == g_claimantKey) {   // the host took the claim, or its echo
        g_echoes.fetch_add(1, std::memory_order_acq_rel);
        return;
    }
    if (g_decided.load(std::memory_order_acquire)) return;
    g_landSlotKey = key;
    g_how.store(static_cast<int>(how), std::memory_order_release);
    g_decided.store(true, std::memory_order_release);
}

void Fail(const char* what) {
    UE_LOGW("disc-race: FAIL %s", what);
    Say(Outcome::Fail, what);
}

// HOST: both discs spawned beside the host's player, their keys named. The holder's is spawned only for a race arm.
bool SpawnDiscs(bool race, void*& holder, void*& claimant) {
    void* cls = R::FindClass(L"prop_floppyDisc_R_C");
    void* pawn = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!cls || !pawn || !E::TryGetActorLocation(pawn, at)) return false;
    claimant = E::SpawnActor(cls, {at.X + 100.f, at.Y, at.Z + 50.f});
    if (race) holder = E::SpawnActor(cls, {at.X + 100.f, at.Y + 60.f, at.Z + 50.f});
    g_claimantKey = KeyOf(claimant);
    g_holderKey = KeyOf(holder);
    return claimant && !g_claimantKey.empty() && (!race || (holder && !g_holderKey.empty() && g_holderKey != g_claimantKey));
}

void RunHost(const std::string& arm) {
    const bool race = arm != "rejoin_same";
    if (!disc_drill::HostWorldUp()) return;
    if (!PS::WaitFor("the contested device", kStepSec, [] {
            OnGameThread([] { g_device = FindDevice(); });
            return g_device != nullptr;
        }))
        return;
    bool occupied = true;
    OnGameThread([&] { occupied = Occupied(g_device); });
    if (occupied) return Say(Outcome::Invalid, "the host's slot holds a disc before the drill");
    if (!PS::Await("client_ready", 480)) return;
    void* holder = nullptr;
    void* claimant = nullptr;
    bool spawned = false;
    OnGameThread([&] {
        spawned = SpawnDiscs(race, holder, claimant);
        if (spawned) coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirth);
    });
    if (!spawned) return Say(Outcome::Invalid, "the discs could not be spawned or carry no key");
    PS::Mark("keys", Narrow(g_claimantKey) + " " + Narrow(g_holderKey));
    if (!PS::Await("armed", kStepSec)) return;

    if (race) {
        // The same poll: the word that makes the client insert, and the host's own insert as it is said.
        PS::Mark("go");
        OnGameThread([&] { Insert(g_device, holder); });
        std::wstring key;
        std::string said;
        const bool took = PS::WaitFor("the holder's disc in the host's slot", kStepSec, [&] {
            OnGameThread([&] { key = SlotKey(g_device); });
            return key == g_holderKey || key == g_claimantKey || PS::Peek("void", said);
        }, false);
        if (key == g_claimantKey || PS::Peek("void", said)) {
            PS::Mark("void");
            return Say(Outcome::Invalid, "no contest: the client's claim took the host's slot before the host's insert");
        }
        if (!took) return Say(Outcome::Invalid, "the host's insert did not fill its slot");
        UE_LOGI("disc-race: the host inserted the holder's disc (key '%ls')", g_holderKey.c_str());

        std::string word;
        const bool ended = PS::WaitFor("the claimant's disc born here, or the client's word", kEventSec, [&] {
            return g_born.load(std::memory_order_acquire) || PS::Peek("void", said) ||
                   (PS::Peek("client_applied", word) && word.compare(0, 3, "bad") == 0);
        });
        if (!ended) return;
        if (!g_born.load(std::memory_order_acquire) && PS::Peek("void", said))
            return Say(Outcome::Invalid, "no contest: the client's insert met a taken slot");
        if (!g_born.load(std::memory_order_acquire)) {
            UE_LOGW("disc-race: the client reports %s", word.c_str());
            return Fail("the client's disc was lost");
        }
        UE_LOGI("disc-race: the claimant's disc was born on the host; its slot then held key '%ls'", g_bornSlotKey.c_str());
        if (g_bornSlotKey != g_holderKey) return Fail("at the claimant's birth the host's slot does not hold the holder's disc");
        if (!PS::AwaitText("client_applied", word, kStepSec)) return;
        if (word != "ok " + Narrow(g_holderKey)) {
            UE_LOGW("disc-race: the client reports %s", word.c_str());
            return Fail("the client's slot does not hold the holder's disc");
        }
        UE_LOGI("disc-race: DONE on host");
        return Say(Outcome::Pass, "both discs exist: the slot holds the holder's on both peers and the claimant's was born in the host's world");
    }

    // rejoin_same: the client holds the disc the host accepted and sends its claim again; the host answers and refuses nothing.
    std::string word;
    if (!PS::AwaitText("resent", word, kEventSec)) return;
    FSS::dev::SwapCounts counts{};
    std::wstring key;
    OnGameThread([&] {
        counts = FSS::dev::Counts();
        key = SlotKey(g_device);
    });
    UE_LOGI("disc-race: the claim was sent again: the host refused %u, its slot holds key '%ls'; the client says %s", counts.refused,
            key.c_str(), word.c_str());
    if (word.compare(0, 2, "ok") != 0) return Fail("the client ejected or lost its disc on the re-sent claim");
    if (counts.refused != 0) return Fail("the host refused a claim for the disc it holds");
    if (key != g_claimantKey) return Fail("the host's slot does not hold the re-sent claim's disc");
    UE_LOGI("disc-race: DONE on host");
    Say(Outcome::Pass, "a claim for the disc the slot holds was answered, with no refusal and no eject");
}

// The claimant's disc standing in this world, by its key (the prop key index, which holds every live keyed prop). Game thread.
void* ClaimantDisc() { return coop::prop_key_index::Find(g_claimantKey); }

void RunClient(const std::string& arm) {
    const bool race = arm != "rejoin_same";
    if (!disc_drill::HostPuppetUp()) return;
    if (!PS::WaitFor("the contested device", kStepSec, [] {
            OnGameThread([] { g_device = FindDevice(); });
            return g_device != nullptr;
        }))
        return;
    PS::Mark("client_ready");
    std::string keys;
    if (!PS::AwaitText("keys", keys, 480)) return;
    const size_t cut = keys.find(' ');
    g_claimantKey = Widen(keys.substr(0, cut));
    g_holderKey = cut == std::string::npos ? std::wstring() : Widen(keys.substr(cut + 1));
    void* disc = nullptr;
    if (!PS::WaitFor("the claimant's disc to cross", kStepSec, [&] {
            OnGameThread([&] { disc = ClaimantDisc(); });
            return disc != nullptr;
        }))
        return;
    bool occupied = true;
    FSS::dev::SwapCounts before{};
    OnGameThread([&] {
        occupied = Occupied(g_device);
        FSS::dev::SetLandingObserver(&OnLanding);
        before = FSS::dev::Counts();
    });
    if (occupied) return Say(Outcome::Invalid, "this client's slot holds a disc before the drill");
    PS::Mark("armed");
    if (race && !PS::Await("go", kStepSec)) return;

    OnGameThread([&] { Insert(g_device, disc); });
    std::wstring key;
    std::string said;
    bool filled = false;
    PS::WaitFor("the claimant's disc in this slot", kStepSec, [&] {
        OnGameThread([&] {
            filled = Occupied(g_device);
            key = SlotKey(g_device);
        });
        return filled || PS::Peek("void", said);
    }, false);
    if (!filled) return Say(Outcome::Invalid, "this client's insert did not fill its slot");
    if (key != g_claimantKey) {
        PS::Mark("void");
        return Say(Outcome::Invalid, key == g_holderKey ? "no contest: the slot was taken before this client's insert"
                                                        : "the slot's record does not carry the inserted disc's key");
    }
    UE_LOGI("disc-race: the client inserted the claimant's disc (key '%ls')", g_claimantKey.c_str());

    if (!race) {
        // The host accepts the claim and answers; the claim sent again must be answered the same way.
        if (!PS::WaitFor("the host's answer to the claim", kEventSec, [] { return g_echoes.load(std::memory_order_acquire) >= 1; })) return;
        const int first = g_echoes.load(std::memory_order_acquire);
        OnGameThread([] { FSS::dev::ResendClaim(g_deviceKey); });
        if (!PS::WaitFor("the host's answer to the claim sent again", kEventSec, [&] { return g_echoes.load(std::memory_order_acquire) > first; })) return;
        FSS::dev::SwapCounts after{};
        OnGameThread([&] {
            after = FSS::dev::Counts();
            key = SlotKey(g_device);
        });
        const bool ok = after.ejected == before.ejected && after.overwrote == before.overwrote && key == g_claimantKey && !g_decided.load();
        UE_LOGI("disc-race: the claim sent again was answered: ejects %u -> %u, slot key '%ls'", before.ejected, after.ejected, key.c_str());
        PS::Mark("resent", ok ? std::string("ok") : "bad");
        if (!ok) return Fail("the claim for the disc this slot holds ejected or lost it");
        UE_LOGI("disc-race: DONE on client");
        return;
    }

    // The contest ends at the first canonical that is not an echo of the claim: the claimant's eject has finished, or (red) the
    // host's disc was written over its own.
    if (!PS::WaitFor("the host's canonical to land", kEventSec, [&] { return g_decided.load(std::memory_order_acquire) || PS::Peek("void", said); })) return;
    if (PS::Peek("void", said)) return Say(Outcome::Invalid, "no contest: the host's insert met this client's claim first");
    const auto how = static_cast<FSS::dev::Landing>(g_how.load(std::memory_order_acquire));
    bool stands = false;
    OnGameThread([&] { stands = ClaimantDisc() != nullptr; });   // spawned by the eject's body, which ran before the landing
    UE_LOGI("disc-race: landing %d: this slot holds key '%ls' (the holder's is '%ls'); the claimant's disc %s", static_cast<int>(how),
            g_landSlotKey.c_str(), g_holderKey.c_str(), stands ? "stands in the world" : "stands nowhere");
    if (g_landSlotKey != g_holderKey) {
        PS::Mark("client_applied", "bad the slot holds another disc than the holder's");
        return Fail("after the canonical this client's slot does not hold the holder's disc");
    }
    if (!stands) {
        PS::Mark("client_applied", "bad the claimant's disc stands nowhere");
        return Fail("the claimant's disc is gone: the holder's disc was written over it");
    }
    PS::Mark("client_applied", "ok " + Narrow(g_landSlotKey));
    UE_LOGI("disc-race: DONE on client");
}

}  // namespace

DWORD WINAPI DiscRaceThread(LPVOID /*arg*/) {
    const std::string arm = Arm();
    g_tag = arm == "race_laptop" ? "disc-race-laptop" : arm == "rejoin_same" ? "disc-race-same" : "disc-race-box";
    g_kind = arm == "race_laptop" ? FS::DeviceKind::Laptop : FS::DeviceKind::ServerBox;
    if (!PS::Begin(g_tag.c_str())) return 0;
    if (IsClientRole()) RunClient(arm);
    else RunHost(arm);
    return 0;
}

}  // namespace harness::autotest
