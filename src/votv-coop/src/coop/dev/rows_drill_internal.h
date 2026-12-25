// coop/dev/rows_drill_internal.h -- what the halves of the creature rows' drill share (src-local). See
// coop/dev/rows_drill.h. The turns are drill_turns.h's under the tag and signal stem `rows`.

#pragma once

#include "drill_turns.h"  // the two-peer turns (src-local)

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::dev::rows_drill::detail {

namespace TU = coop::dev::drill_turns;

enum Cls : int { kKrampus, kFunguy, kSlither, kCheese, kAntibreather, kClasses };
struct ClassRow {
    const wchar_t* cls;
    const wchar_t* path;
    const wchar_t* row;  // the class whose family row is this one's
};
inline constexpr ClassRow kClass[kClasses] = {
    {L"npc_krampus_C", L"/Game/objects/npc/npc_krampus.npc_krampus_C", L"npc_krampus_C"},
    {L"npc_funguy_C", L"/Game/objects/npc/npc_funguy.npc_funguy_C", L"npc_funguy_C"},
    {L"npc_goreSlither_C", L"/Game/objects/npc/npc_goreSlither.npc_goreSlither_C", L"npc_goreSlither_C"},
    {L"npc_goreSlither_cheese_C", L"/Game/objects/npc/npc_goreSlither_cheese.npc_goreSlither_cheese_C",
     L"npc_goreSlither_C"},
    {L"antibreather_C", L"/Game/objects/antibreather.antibreather_C", L"antibreather_C"},
};

inline constexpr char kJoinMark[] = "rows_join_stands";    // the host: the creatures stand, with the mushroom's type
inline constexpr char kThirdIn[] = "rows_third_in";        // the third peer's first life has joined
inline constexpr char kThirdAnswer[] = "rows_third_judged";
inline constexpr int kMushroom = 3;                        // the antibreather's mouth mushroom the drill sets
std::string WatchingName(int n);                           // the guest: command n has its baselines

// ---- the reads both sides make (rows_drill_reads.cpp). Game thread. ----

void* Property(void* obj, const wchar_t* name);  // the object a property holds, or null
bool ReadBool(void* obj, const wchar_t* name, bool& out);
bool ReadInt(void* obj, const wchar_t* name, int32_t& out);
bool ReadFloatAt(void* obj, const wchar_t* name, float& out);
bool ReadHidden(void* actor, bool& out);
float Health();                                 // this player's, -1 when unread
int Events();                                   // the gamemode's running events, -1 when unread
uint32_t Count(const wchar_t* className);       // live instances here
bool MontagePlaying(void* actor);               // its mesh plays a montage
bool VoicePlaying(void* actor, const wchar_t* component);
void WatchKrampusHint();                        // the hint feed's watch, once
bool SawKrampusHint();
void ForgetKrampusHint();

// ---- the halves ----

void RunHost(const std::string& list);
void RunGuest();
void RunThird();

}  // namespace coop::dev::rows_drill::detail
