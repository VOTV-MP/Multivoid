// coop/dev/own_roll_drill_detail.h -- [dev] what the halves of the own-roll drill (coop/dev/own_roll_drill.h) share: the
// world's reads and calls (own_roll_drill_world.cpp), the refusals' table (own_roll_drill_rows.cpp) and the guest's turns
// (own_roll_drill_guest.cpp). Src-local. Every read and call is game thread unless it says otherwise.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::dev::own_roll_drill::detail {

inline constexpr int kDay = 8;                             // the displayed day: stored less one, and the spawner asks 7
inline constexpr int32_t kHalf = 120;                      // the touches left as the guest comes
inline constexpr int32_t kLow = 8;                         // the last count sent before the ending
inline constexpr wchar_t kRockKey[] = L"ownroll-rock";     // the rock the guest throws
inline constexpr wchar_t kRuneBoxClass[] = L"airRuneBox_C";
inline constexpr wchar_t kRuneClass[] = L"prop_rune_0_C";  // what the air box bears
inline constexpr wchar_t kStoneClass[] = L"prop_greenfireStone_C";
inline constexpr float kRuneBoxUpCm = 100.f;               // the stood air box's centre over its floor
inline constexpr float kRuneStandCm = 280.f;               // where the thrower stands from it, past its sides
inline constexpr float kRestCm = 0.5f;                     // two reads of a resting prop
inline constexpr int kRestReads = 10;                      // this many quiet reads in a row, one each 100 ms

void* First(const wchar_t* cls);                // one live instance by the class's own name, or null
std::vector<void*> Live(const wchar_t* cls);    // every one, read off the object array, so a birth counts at once
bool CallVerb(void* obj, const wchar_t* fn);    // the function by reflection, its parameters zeroed
uint32_t EidOf(void* actor);                    // 0 for none
std::wstring KeyOf(void* prop);                 // a prop's key, "" for none
void* ByKey(const wchar_t* cls, const std::wstring& key);
std::string Narrow(const std::wstring& s);      // keys and names are plain ASCII
std::wstring Wide(const std::string& s);
std::vector<std::string> Words(const std::string& line);  // parted by spaces. Any thread
void* FireOf(uint32_t eid);                     // the green fire behind the element, or null
int32_t Left(void* fire);                       // its touches left, -1 when unread
bool TouchTo(void* fire, int32_t left);         // the game's own touches until `left` remain
bool BaseSpot(ue_wrap::FVector& out);           // the stand beside the base's bed
bool ToBase();                                  // this player put there (the director's own stage anchor)
bool OpenSpot(ue_wrap::FVector& floor);         // level open ground near the base, clear kRuneStandCm every way

// An air box of the level's class stood over `floor`, big enough to throw into. The level's own hangs some 800 m up with
// no floor under it, where no player stands. False when it was not stood or did not take its size.
bool StandRuneBox(const ue_wrap::FVector& floor);

// Whether `prop` lies still: read each call, true once kRestReads in a row agreed. `at` and `quiet` are the caller's.
bool AtRest(void* prop, ue_wrap::FVector& at, int& quiet);
float Distance(const ue_wrap::FVector& a, const ue_wrap::FVector& b);

// GUEST: every level roll of the table's nine tried once, refused once and nothing born. Any thread; `ok`, `FAIL <the
// rolls that failed>` or `INVALID <why>`.
std::string CheckRows();

// GUEST: one of the host's commands. Any thread.
std::string RunCommand(int n, const std::string& command);

}  // namespace coop::dev::own_roll_drill::detail
