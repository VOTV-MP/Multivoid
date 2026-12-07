// coop/dev/prop_act_verb_drill_detail.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what the chest and hive drill's files
// share. prop_act_verb_drill.cpp holds the arm, the words, the verdict and the tick; _host.cpp the host's fixtures and judgement;
// _peers.cpp the asker's and the witness's steps. Game thread only.

#pragma once

#include "coop/session/rig_verdict.h"

#include <cstddef>
#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::prop_act_verb_drill::detail {

enum class Arm : uint8_t { Off, Chest, Hive, Race, Far, Census, Join, Nest, Dodec, Rune, Crate, HiveOwn };
enum class Who : uint8_t { Host, Asker, Witness };

inline constexpr uint8_t kAskerSlot = 1, kWitnessSlot = 2;

// The words of the DevDrillMarker lane (tag kPropActVerb). The host's first words are its props' element ids (the chest's and the
// hive's, or the one prop's of the nest, dodecahedron and rune arms); a control word is below kControlMax; a data word has the
// high bit: kData | what << 24 | flags << 16 | value & 0xFFFF, `what` the state kind (1 the chest's, 2 the hive's, 7 the nest's,
// 8 the dodecahedron's, 9 the rune's, 11 the crate's).
inline constexpr uint32_t kAskedOpen = 1;      // asker to host: its open (the rune arm: its grab) was pressed, and asked unless the red let it run
inline constexpr uint32_t kAskedGold = 2;      // asker to host: its gold was pressed
inline constexpr uint32_t kAskedBees = 3;      // asker to host: its bees were pressed
inline constexpr uint32_t kAskedHoney = 4;     // asker to host: its honey was pressed
inline constexpr uint32_t kHeld = 5;           // asker to host (race): its commit is kept unsent
inline constexpr uint32_t kRelease = 6;        // host to asker (race): send the kept commit
inline constexpr uint32_t kWitnessAsked = 7;   // witness to host (race): its ask was pressed
inline constexpr uint32_t kGoAsk = 8;          // host to witness (race): ask the hive now
inline constexpr uint32_t kFilled = 9;         // host to asker (hive): the hive is full, take its honey
inline constexpr uint32_t kForged = 10;        // asker to host (far): the forged open was asked and answered
inline constexpr uint32_t kEnded = 11;         // either peer: it said its verdict, the other stops
inline constexpr uint32_t kJudge = 12;         // host to joiner (join, life 2 on): the data words that follow are the state to find
inline constexpr uint32_t kReady = 13;         // witness to host (census): both of its copies are bound
inline constexpr uint32_t kCopyUp = 14;        // asker to host (nest, dodec): its copy is bound
inline constexpr uint32_t kWoke = 15;          // asker to host (nest): its copy shows the host's wake, put the nest out now
inline constexpr uint32_t kTook = 16;          // witness to host (chest, hive, census): it took the host's final word and is judging
inline constexpr uint32_t kSettled = 17;       // host to witness: the host took kTook, the one answer after the state messages it sent
inline constexpr uint32_t kControlMax = 18;
inline constexpr uint32_t kData = 0x80000000u;
inline constexpr uint32_t kChestState = 1, kHiveState = 2;
inline constexpr uint32_t kNestState = 7, kDodecState = 8, kRuneState = 9;   // `what` of the new families' words: their state kinds
inline constexpr uint32_t kCrateState = 11;                                  // the crate's: its own arm, and the join arm's sixth prop
inline constexpr const wchar_t* kCratePath = L"/Game/objects/prop_arirContainer_v2.prop_arirContainer_v2_C";

// The props the arms spawn. An arm's props are named in the order PropsOf gives: the host's element id words, and the join arm's
// judge words. The nest, dodecahedron and rune arms spawn one each, and their verdict is the asker's, at the host's data word.
enum class Prop : uint8_t { Chest, Hive, Nest, Dodec, Rune, Crate };
inline constexpr size_t kPropCount = 6;
inline constexpr uint32_t kStateOf[kPropCount] = {kChestState, kHiveState, kNestState, kDodecState, kRuneState, kCrateState};
inline constexpr uint8_t kNestAwake = 1;                          // the nest's and the rune's one byte
inline constexpr uint8_t kDodecActive = 1;                         // the dodecahedron's one byte, isActive

inline constexpr uint8_t kChestKey = 1, kChestOpen = 2, kChestGold = 4;   // PropActState flags of the chest
inline constexpr uint8_t kHiveBees = 1, kHiveFull = 2;                    // and of the hive
inline constexpr int32_t kGoldPoints = 5000;
inline constexpr int32_t kJoinHoney = 47;      // the join arm's exact honey, not a step of ten
inline constexpr float kFarCm = 2000.f;
inline constexpr float kWalkReachCm = 150.f;
inline constexpr int kWalkDeadlineS = 120;
inline constexpr uint64_t kBoundMs = 90000;    // every wait that ends on no event says INVALID after this

constexpr uint32_t Data(uint32_t what, uint8_t flags, int32_t value) {
    return kData | (what << 24) | (static_cast<uint32_t>(flags) << 16) | (static_cast<uint32_t>(value) & 0xFFFFu);
}
constexpr bool IsData(uint32_t w) { return (w & kData) != 0; }
constexpr uint32_t WhatOf(uint32_t w) { return (w >> 24) & 0x7Fu; }
constexpr uint8_t FlagsOf(uint32_t w) { return static_cast<uint8_t>((w >> 16) & 0xFFu); }
constexpr int32_t ValueOf(uint32_t w) { return static_cast<int32_t>(w & 0xFFFFu); }

// ---- prop_act_verb_drill.cpp ----
void Tick(coop::net::Session* session);
// The props `arm` spawns, in order; how many.
size_t PropsOf(Arm arm, Prop (&out)[kPropCount]);
// The nest, dodecahedron and rune arms: one prop, no witness, and the asker judges at the host's data word.
bool IsSingleArm(Arm arm);
void Reset();   // a session's end: the verdict latch and the words read start over
Arm CurrentArm();
Who WhoAmI();
bool NeedsWitness();
uint64_t Now();
void Fact(const char* fmt, ...);
// The verdict, said once; the other peer told; nothing after it runs. A bound says Invalid only.
void Finish(coop::rig_verdict::Outcome outcome, const char* fmt, ...);
bool Ended();
// The next marker word this peer has not read, in arrival order; false when none is waiting.
bool NextWord(uint32_t& word);
void SendWord(coop::net::Session& s, uint32_t word);
void SendWordTo(coop::net::Session& s, int slot, uint32_t word);
uint32_t EidOf(void* prop);
// The drill's view of a family's bytes as a pair: the first byte is the flags, and a little-endian int32 after it, when the bytes
// hold one, is the value (the chest's state is its flags alone, the hive's the flags and its honey).
void Decode(const uint8_t* bytes, uint8_t len, uint8_t& flags, int32_t& value);
// A state family's prop's state as the family reads it: false for a prop of none.
bool ReadState(void* prop, uint8_t& flags, int32_t& value);
// The live wasp swarms (waspSwarm_C) on this peer: a honey take sends one, the host's, mirrored on every peer.
int LiveSwarms();
// SwarmsBaseline marks every live swarm as seen; SwarmsBornAt counts each swarm seen since then whose first sight is within
// 5 m of `prop` (a nest's swarms elsewhere come and go), dead or alive now. Polled each tick, so a swarm is seen where it is born.
void SwarmsBaseline();
int SwarmsBornAt(void* prop);
// The local player's hand takes list_props' row `row`; its item is shown; it is used on `prop` (the game's playerUsedOn).
bool LocalTakeIntoHand(const char* row);
bool LocalHandReady();
bool LocalPressUse(void* prop);
// HOST: the prop's family writes the pair as its bytes onto the host's copy and tells every client; false when it did not.
bool SeedState(void* prop, uint8_t flags, int32_t value);
// The nest arm's evidence line: what the copy's cloud and cue read through the engine's IsActive, and the cloud's bWasDeactivated,
// at this moment (`when` names the moment).
void LogNestCloud(void* nest, const char* when);
// The pending ask of this client's prop_act record closed (its reply taken, and a replay run and committed).
bool AskDone();

// ---- prop_act_verb_drill_host.cpp ----
void HostTick(coop::net::Session& s);
// HOST: a prop of the class at `path`, `ahead` cm before the host's player and `aside` cm to its right; null when none could be made.
void* Spawn(const wchar_t* path, float ahead, float aside);
void HostReset();
// ---- prop_act_verb_drill_peers.cpp ----
void PeerTick(coop::net::Session& s, Who who);
void PeerReset();
// ---- prop_act_verb_drill_crate.cpp: the crate arm, whole (the host spawns its one crate, the asker presses it) ----
void CrateHostTick(coop::net::Session& s);
void CrateAskerTick(coop::net::Session& s);
void CrateReset();   // a session's end, either role
// A crate copy's alarm cue and its stop sound, each as the engine's IsActive reads it; false when either does not read.
bool CrateAudio(void* copy, bool& cueOn, bool& stopOn);

}  // namespace coop::dev::prop_act_verb_drill::detail
