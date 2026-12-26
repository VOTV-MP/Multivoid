// coop/dev/inventory_pickup_drill_detail.h -- what the pickup drill's core and its two halves share (see
// coop/dev/inventory_pickup_drill.h): the three things, the lines the peers say, the once-only verdict and the census.
// Co-located private header (src tree, not include/).

#pragma once

#include "coop/props/prop_key_index.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/inventory.h"

#include <cstdint>
#include <string>

namespace coop::net { class Session; }

namespace coop::dev::inventory_pickup_drill::detail {

// The lobby chat lines the peers say to each other.
inline const std::string kHostSeeded = "inv-pickup host seeded ";       // then the three keys
inline const std::string kHostLife = "inv-pickup life ";                // then which life of the guest this is
inline const std::string kClientChecked = "inv-pickup life 2 checked";

inline constexpr uint64_t kBoundMs = 60000;        // a failure bound for each wait, never a delay
inline constexpr uint64_t kFeedEveryMs = 200;      // the chat feed's read, a few times a second
inline constexpr float kDrillFood = 37.f, kDrillSleep = 61.f;
inline constexpr float kReachCm = 120.f;           // the guest's walk stops this far off a thing

// What the guest pockets, one of each. A plain item proves the profile returns a record at all; the other two HOLD DATA, a
// drive its signal row and a disc its `data` strings and read-write count, so the rejoin is judged on VALUES too.
enum class Kind { Plain, Drive, Disc };
struct Thing {
    const char* label;
    Kind kind;
    const wchar_t* cls;
};
inline constexpr Thing kThings[] = {
    {"crowbar", Kind::Plain, L"prop_crowbar_C"},
    {"drive", Kind::Drive, L"prop_drive_C"},
    {"disc", Kind::Disc, L"prop_floppyDisc_R_C"},
};
inline constexpr int kThingCount = 3, kDrive = 1, kDisc = 2;

inline std::wstring g_keys[kThingCount];   // the host's three things, by key, on both peers

// This peer's verdict, once: every later leg of it stops.
void Decide(coop::rig_verdict::Outcome outcome, const char* fmt, ...);
bool Decided();

// The red arm (VOTVCOOP_INV_PICKUP_DRILL_RED=swap): the host expects the drive's contents in the disc.
bool RedSwap();

// This player's body, live and possessed; null until it stands.
void* LocalPlayer();

// The first carried record under `key`, null when none; `count` (optional) receives how many there are.
const ue_wrap::save_record::SaveRecord* FindCarried(const ue_wrap::inventory::PlayerInventory& items, const std::wstring& key,
                                                    int* count = nullptr);

// Whether a live prop here holds one of the three keys: Hit names it in `which`, Pending while the index cannot answer.
coop::prop_key_index::Read StandingInWorld(int& which);

// The keys standing under the three classes on this peer, logged against the census before.
void KeyCensus();

// The two halves' ticks, and the host's save leg (inert unless VOTVCOOP_INV_PICKUP_DRILL_SAVE is set). Game thread.
void HostTick(coop::net::Session& session);
void HostSaveTick(coop::net::Session& session);
void ClientTick();

}  // namespace coop::dev::inventory_pickup_drill::detail
