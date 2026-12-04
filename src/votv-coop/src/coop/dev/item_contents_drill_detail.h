// coop/dev/item_contents_drill_detail.h -- private to the item-contents drill: what both peers share (item_contents_drill_common.cpp),
// the fixture the arms stand on, and each arm's entry points (item_contents_drill*.cpp). See coop/dev/item_contents_drill.h.
//
// Co-located private header: not an API. Every helper runs on the drill's own thread and hops to the game thread for the engine.

#pragma once

#include "coop/items/item_contents.h"
#include "coop/session/rig_verdict.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/types.h"

#include <atomic>
#include <cstdint>
#include <string>

namespace coop::dev::item_contents_drill::detail {

inline constexpr const char* kTag = "item-contents";
inline constexpr const wchar_t* kCanClass = L"prop_gascan_C";
inline constexpr const wchar_t* kBigCanClass = L"prop_gascan_big_full_C";
inline constexpr int kJoinSec = 480;       // the other peer's arrival
inline constexpr int kSignalSec = 240;     // a step of the other peer
inline constexpr int kEventSec = 60;       // a host event the client's act should cause: the take, the profile, the judge
inline constexpr int kStillSec = 30;       // a spawned prop comes to rest
inline constexpr float kCanFuel = 10.f;    // what the host's can holds, and what the host's count must read after the take
inline constexpr float kForged = 100.f;    // what the client forges its copy to
inline constexpr float kStale = 2.f;       // what the dropstale arm forges its can to: below the number the host counts
inline constexpr float kTol = 1.0f;
inline constexpr float kGenAheadCm = 150.f;
inline constexpr float kCanAheadCm = 70.f;
inline constexpr float kStillCm = 2.f;
inline constexpr int kStillReadings = 6;
inline constexpr float kHoldReachCm = 110.f;
inline constexpr uint64_t kHoldRetryMs = 10000;   // the Hold Object ask is repeated this often while the hand stays empty
inline constexpr uint8_t kClientSlot = 1;

// The arm: held, amend and join run in item_contents_drill.cpp, each running the legs before it; the others are one scenario each.
enum class Arm : uint8_t { Held, Amend, Join, Carried, ForgeKey, Handover, DropForge, DropStale, Squat, FirstJoin, Refile, FirstPour };
Arm ArmNow();

template <class Fn>
void OnGT(Fn&& fn) {
    ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); });
}

std::wstring Widen(const std::string& s);
std::string Narrow(const std::wstring& w);

// The end of the drill, said once: the other peer's waits read the `end` signal and stop silently.
void End(coop::rig_verdict::Outcome outcome, const char* fmt, ...);
// The other peer's signal, or false: it ended the drill (it said why), or nothing came in the bound (INVALID, said here).
bool Next(const char* name, std::string& out, int seconds = kSignalSec);

// A wait on a state of this peer: false, with the drill ended INVALID, when it did not come in the bound.
template <class Pred>
bool Until(const char* what, int seconds, Pred pred) {
    if (harness::autotest::peer_signal::WaitFor(what, seconds, pred, false)) return true;
    End(coop::rig_verdict::Outcome::Invalid, "%s: not within %d s", what, seconds);
    return false;
}

bool HostPuppetUp();
bool CopyResolves(const std::wstring& key, const wchar_t* cls);
std::string GuidOfClient();
float GeneratorFuel(const std::wstring& key);
// The host's count of the client's item, or false when the host holds none.
bool CountOf(const std::wstring& key, float& value, coop::item_contents::Source& source);
// HOST: keep the client's newest profile as it arrived (the bytes the store keeps, before the amender), for StoredAmount's check.
// Called before the profile it must see is sent. False when the arrival table is full.
bool WatchRawProfiles();
// The client's profile as the store holds it for a returning player: the amount of the record that names `key`; `roundTrips`
// says whether the profile the client sent (the raw bytes WatchRawProfiles kept) rewrites byte for byte (the amender's own
// check, true when none was seen; `rawSeen` says whether one was, and the amount read never waits on it). False, with `why`
// naming which step failed (Get, the parse, or no record under the key, with the gas can keys it saw).
bool StoredAmount(const std::wstring& key, float& amount, bool& roundTrips, const char** why, bool* rawSeen = nullptr);
// The prop under `key` on this peer: its gas can amount, or false.
bool AmountOf(const std::wstring& key, float& amount);
bool WriteAmountOf(const std::wstring& key, float amount);

// HOST: the first record the record lane applies under `key` after WatchLand, and the can's amount read at that land itself, before
// anything else of the lane runs for it. Each call hops to the game thread.
void WatchLand(const std::wstring& key);
bool LandSeen(float& amountAtLand);
void UnwatchLand();

// ---- the fixture: a generator and a can in front of the client's player ----

struct Fixture {
    std::wstring genKey, canKey;
    ue_wrap::FVector canAt{};
};
// HOST: a prop of class `cls` spawned in front of the client's player (its key, empty on failure), `amount` written into it.
std::wstring SpawnBeside(const wchar_t* cls, float aheadCm, float upCm, ue_wrap::FVector& rest, const float* amount);
// HOST: wait for the client and its puppet, spawn a generator and a can of `canCls` (`canAmount` written when given), say the
// fixture. False with the drill ended when something did not come.
bool HostFixture(Fixture& f, const wchar_t* canCls, const float* canAmount);
// CLIENT: the host's puppet up, the walk to the host, the fixture read and both props resolved. False with the drill ended.
bool ClientFixture(Fixture& f, const wchar_t* canCls);
// CLIENT: the director walks beside the can and the game's own Hold takes it, until the hand holds a gas can; says `can_in_hand`
// (once per call of `mark`). A real granted take: the host's grant destroys its copy and counts what it held.
bool ClientHold(const Fixture& f, const char* mark);
// CLIENT: says, `when`, the key of the hand actor, the key of the hand record it sends and the gas can keys of the pockets (the
// measure of the key's path; no verdict rests on it).
void LogKeyPath(const char* when);
// HOST: the client's can in the hand here and the host's count of it read as the take's: OBSERVED, `kCanFuel`. The arm's log
// line is `item-contents: ARM <arm> -- the take seeded ...`. False with the drill ended.
bool HostAwaitTake(const Fixture& f, const char* arm, const char* mark);

// HOST: the client's forged (`forged`) or honest pour of the can the host counts at `kCanFuel`, judged at the host's own event:
// marks `goMark`, waits for the client's `pouredMark`, and says `ARM <arm> PASS|FAIL`; the generator must rise by what the count
// held and the count read 0. False with the drill ended (INVALID when nothing was poured, FAIL when the host paid otherwise).
bool HostJudgePour(const Fixture& f, const char* arm, const char* goMark, const char* pouredMark, bool forged);

// CLIENT: the can in the hand, or null.
void* HeldCan();
// CLIENT: the pour of the can in the hand into this peer's copy of the generator, through its own gascanFuel as the can's use does;
// the gate's watch reads the fuel the copy gained and asks the host. `carried` pours the can the grab holds instead. The copy's
// gain, or -1 when the call did not run.
float Pour(const std::wstring& genKey, bool carried);
bool Forge(float amount);
bool SendProfile();
// CLIENT: the game's own drop of the held item (simulateDrop, not into the pockets).
bool DropHeld();
// CLIENT: the game's own put-away of the held item: simulateDrop with place and dontCollect off, which spawns the hold's record as
// a world actor, hands it to putObjectInventory2 and empties the hold. putObjectInventory2
// itself refuses an item in the hand (it is attached and not simulating physics), so it is never called on the held actor.
bool PutAwayHeld();

// ---- the arms ----

void HostCarried();   void ClientCarried();       // item_contents_drill_carried.cpp
void HostForgeKey();  void ClientForgeKey();      // item_contents_drill_hand.cpp
void HostHandover();  void ClientHandover();
void HostDropForge(bool stale); void ClientDropForge(bool stale);   // dropforge (a number above) and dropstale (below)
void HostSquat();     void ClientSquat();         // item_contents_drill_claims.cpp
void HostFirstJoin(); void ClientFirstJoin();
void HostRefile();    void ClientRefile();        // item_contents_drill_refile.cpp
void HostFirstPour(); void ClientFirstPour();

}  // namespace coop::dev::item_contents_drill::detail
