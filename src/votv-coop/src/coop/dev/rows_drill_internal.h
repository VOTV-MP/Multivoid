// coop/dev/rows_drill_internal.h -- what the halves of the creature rows' drill share (src-local). See
// coop/dev/rows_drill.h. The turns are drill_turns.h's under the tag and signal stem `rows`.

#pragma once

#include "drill_turns.h"  // the two-peer turns (src-local)

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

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

// ---- a step's creature and this player (rows_drill_reads.cpp) ----

struct Body {
    ue_wrap::CachedObjRef ref;  // a creature the host stood
};
inline void* Live(const Body& b) { return b.ref.Get(); }

void* Me();  // this player, or null. Game thread

// The host stands `cls`, loaded from `path`, 15 m from the actor `of` answers, `turn` degrees off its front and `lift`
// cm up, with its element; false, and said, when it could not. Called off the game thread, `of` runs on it.
bool Raise(const wchar_t* cls, const wchar_t* path, Body& out, void* (*of)(), float lift = 0.f, float turn = 0.f);

bool BringTo(const Body& b, void* of, float dx);  // the creature `dx` cm aside of the actor `of`. Game thread
bool Bring(const Body& b, float dx);              // the same onto the guest, on the host. Game thread
void Remove(const Body& b);                       // the creature destroyed. Off the game thread
// This player crouched or upright by the game's own call, and the camera come to rest: "ok", or what is wrong. Off the
// game thread (rows_drill_guest.cpp).
std::string SetCrouch(bool on);
bool OnFeet();  // waits for this player to be alive and not lying down. Off the game thread
// This player stands on something and has no landscape above them: empty, or what is wrong. A player under the map or
// falling through it measures nothing. Waits 10 s for a landing. Off the game thread.
std::string GroundFault();
// Is a landscape over a head at `head`, looked for from the sky down past trees and roofs? Empty when none is, or what is
// wrong. `asker` is an actor of the world. Game thread.
std::string SkyFault(void* asker, const ue_wrap::FVector& head);

// ---- the halves ----

void RunHost(const std::string& list);
void RunGuest();
void RunThird();

// The host sends `command` and waits until the guest has its baselines (or has answered it), so what the host does
// next is after them. `n` is the command's number; false, and said, when the guest never watched. Off the game thread.
bool SendWatched(const std::string& command, int& n);  // rows_drill_host.cpp

// ---- the follower step: the guest's half and the readings (rows_drill_follow.cpp) ----

inline constexpr wchar_t kFollower[] = L"npc_arirFollower_C";
inline constexpr wchar_t kSlapper[] = L"arirSlapper_C";
// Two list_props rows and the class of the item each one puts in a hand.
inline constexpr wchar_t kFoodItem[] = L"burger";
inline constexpr wchar_t kFoodCls[] = L"prop_food_C";
inline constexpr wchar_t kThingItem[] = L"brick";
inline constexpr wchar_t kThingCls[] = L"prop_C";

std::vector<void*> InstancesOf(const wchar_t* cls);  // the live actors of exactly `cls` here. Game thread
float Cm(const ue_wrap::FVector& a, const ue_wrap::FVector& b);
// `obj` is a live prop of the class `cls` under the list_props name `item`. Game thread.
bool IsThing(void* obj, const wchar_t* cls, const wchar_t* item);
// What this machine reads of the follower step now, as one line: Show writes it, Trace at most every 200 ms and only
// when a word of it changed or 2 s passed. On the host `body` is the follower the part stood. Game thread.
void Show(bool host, const char* part, const Body& body);
void Trace(bool host, const char* part, const Body& body);
// The guest's turn of the step, command `n`: its answer, or empty when `verb` is not one of the step's.
std::string FollowGuest(int n, const std::string& verb, std::istringstream& args);

// ---- the meow a follower makes over a stolen kerfur, watched by both halves (rows_drill_follow.cpp). Game thread. ----

bool IsMeow(void* sound);
// A pre hook of the drill's own on the native of `row`, installed once and armed: the function, null when it is not in.
// ufunction_hook::SetArmed stops it.
void* WatchCalls(const ue_wrap::facts::Function& row, ue_wrap::ufunction_hook::PreNativeCallback hook);

// ---- the follower step: the host's parts (rows_drill_rob.cpp) ----

bool FollowHost();  // the host's step, off the game thread

// ---- the slapper in the base's room (rows_drill_slapper.cpp) ----

bool SlapperHost();  // the host's step, off the game thread

// ---- the ariral between two players, both halves (rows_drill_pair.cpp) ----

bool PairHost();  // the host's step, off the game thread
// The guest's turn of the step: its answer, or empty when `what` is not one of the step's.
std::string PairGuest(const std::string& what, std::istringstream& args);

// ---- the gun-thief step: the guest's half and what both halves use (rows_drill_gunthief_guest.cpp) ----

inline constexpr wchar_t kThiefCls[] = L"npc_arirGunStealer_C";
inline constexpr wchar_t kThiefEventCls[] = L"event_arirStealsGun_C";
inline constexpr wchar_t kGunCls[] = L"prop_arirGun_C";
inline constexpr wchar_t kGunItem[] = L"arirGun";  // its list_props row and its key
inline constexpr char kThiefAtFirst[] = "rows_thief_first_";  // + the command's number: the guest saw the first place

bool TickThiefEvent();  // this machine's event rolls once; false when it has none or the call did not run. Game thread
bool TakeGunInHand();   // this player's hand takes the gun under its key. Off the game thread
bool EmptyHand();       // and holds nothing. Off the game thread
void* HandActor();      // the actor this player's hand holds, or null. Game thread
// The guest's turn of the step, command `n`: its answer, or empty when `verb` is not one of the step's.
std::string ThiefGuest(int n, const std::string& verb, std::istringstream& args);

// ---- the gun-thief step: the host's parts (rows_drill_gunthief.cpp) ----

bool GunThiefHost();   // the host's step, off the game thread
bool GunThiefAlone();  // the config names its arm with no guest

// ---- the murder kerfur's steps (rows_drill_fur_*.cpp) ----

bool FurHuntHost();   // the host's hunt, off the game thread
bool FurAloneHost();  // the arm with no guest
// The guest's turn of the hunt, command `n`: its answer, or empty when `verb` is not one of its.
std::string FurHuntGuest(int n, const std::string& verb, std::istringstream& args);
bool FurGraveHost();      // the grave dug by both
bool FurGraveJoinHost();  // the grave a joiner is sent
bool FurGraveLostHost();  // the grave that ends while a joiner loads
std::string FurGraveGuest(int n, const std::string& verb, std::istringstream& args);
void FurGraveNoteLoad();  // the guest, while it joins: the graves its world holds. Game thread

}  // namespace coop::dev::rows_drill::detail
