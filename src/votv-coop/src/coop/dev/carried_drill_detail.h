// coop/dev/carried_drill_detail.h -- what the carried drill's two halves share: the two fills, the bounds, the chat lines of
// the hand step, the read of GObjStack's length and of the containers standing on a peer. A private header of coop/dev/carried_drill*.cpp (src tree, not include/).

#pragma once

#include "ue_wrap/actors/save_record.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::net { class Session; }

namespace coop::dev::carried_drill::detail {

inline constexpr const char* kTag = "carried";

inline constexpr const wchar_t* kPackPath  = L"/Game/objects/prop_backpack.prop_backpack_C";
inline constexpr const wchar_t* kPackClass = L"prop_backpack_C";
// The one pocketed is a gem box: a second backpack does not fit in the player's inventory.
inline constexpr const wchar_t* kBoxPath   = L"/Game/objects/prop_container_gembox.prop_container_gembox_C";
inline constexpr const wchar_t* kBoxClass  = L"prop_container_gembox_C";
inline constexpr const wchar_t* kDiscPath  = L"/Game/objects/prop_floppyDisc_R.prop_floppyDisc_R_C";

// A container's fill: the class of its records and how many. The two differ in both, so a record says which one it was.
struct Fill {
    const wchar_t* cls;
    int count;
};
inline constexpr Fill kWornFill{L"prop_drive_C", 2};              // the backpack, the one worn
inline constexpr Fill kPocketFill{L"prop_floppyDisc_R_C", 3};     // the gem box, the one pocketed

inline constexpr uint64_t kStepBoundMs  = 60000;    // each step of the drill: past it, INVALID
inline constexpr uint64_t kSettleBoundMs = 300000;  // a client's world settling: past it, INVALID
inline constexpr uint64_t kCheckEveryMs = 250;

// carried_drill=drift or display: the client's lines the host waits for around the gem box it holds in its hand.
inline constexpr const char* kClientBefore = "CARRIED c1 before";   // settled, its array's length logged
inline constexpr const char* kClientShown  = "CARRIED c1 shown";    // its display of the box ran its inventory's init
inline constexpr const char* kClientGone   = "CARRIED c1 gone";     // the display is gone

// The arm has the hand step (drift, display), and whether it is that step alone (display).
bool HandArm();
bool HandArmOnly();

// One drill line with the length of this peer's GObjStack at `when`, which it returns; -1 when the array does not resolve.
int32_t LogStackLength(const char* peer, const char* when);

// Whether the records are exactly the fill.
bool Holds(const std::vector<ue_wrap::save_record::SaveRecord>& recs, const Fill& fill);

// "2x prop_drive_C, 1x prop_food_C" in the order first seen, cut at 60 characters; "nothing" for none.
std::string ClassList(const std::vector<ue_wrap::save_record::SaveRecord>& recs);

// A container standing on this peer, as the gamemode's registry holds it.
struct Standing {
    std::wstring cls;
    uint32_t eid = 0;      // 0 when it has no element id
    int32_t index = -1;    // its GObjStack index, -1 when unread
    bool own = false;      // the local player's own inventory
};
std::vector<Standing> StandingContainers();

// The host's steps (carried_drill.cpp) and the client's (carried_drill_client.cpp).
void HostTick(coop::net::Session* s);
void HostReset();
void ClientTick(coop::net::Session* s);
void ClientReset();

}  // namespace coop::dev::carried_drill::detail
