// coop/dev/kerfur_colour_drill_steps.h -- the colour drill's host step machine, under the legs: a step acts, then waits
// for one event (the guest's word, a state seen, a send seen) and bounds it, so the guest has no bound of its own. A
// comparison is asked once the value has been sent on the lane the words ride. Impl-private. Game thread.

#pragma once

#include "kerfur_colour_drill_detail.h"  // co-located private header (src tree, not include/)

#include "ue_wrap/core/cached_obj_ref.h"

#include <cstdint>

namespace coop::dev::kerfur_colour_drill::detail::steps {

inline constexpr int      kGuest = 1;        // the guest's slot
inline constexpr uint64_t kBoundMs = 90000;  // a step whose event never comes says INVALID after this
inline constexpr uint64_t kRejoinBoundMs = 270000;  // the guest's second process boots and joins

using Done = bool (*)();
using Then = void (*)();

// The next step: `then` once `done` holds; past `bound`, INVALID naming `what`.
void Until(const char* what, Done done, Then then, uint64_t bound = kBoundMs);
void AwaitOk(Leg leg, Then then);  // the guest's word that the leg held
void AwaitEid(ue_wrap::CachedObjRef& ref, const char* what, Then then);
// The instance of `className` born after MarkLive that has its element id, into `into`.
void MarkLive(const wchar_t* className);
void AwaitNew(ue_wrap::CachedObjRef& into, const char* what, Then then);
void AwaitLooks(ue_wrap::CachedObjRef& creature, const char* what, Then then);

// Every look of the creature, as the host reads it now, is the one last sent. ForgetSent empties what was sent.
bool LooksSent(void* creature);
void ForgetSent();

bool EidOf(void* actor, uint32_t& eid);
// Spawn `className`, its class loaded first, `ahead` cm before this player and `right` cm to the side, or as far from
// `beside`.
void* Spawn(const wchar_t* className, float ahead, float right, void* beside = nullptr);

// The host's values of the object, then the word that judges the guest's against them.
void JudgeColour(Leg leg, void* actor, Then then);
void JudgeLooks(Leg leg, void* creature, Then then);
void Act(Word word, void* actor, Leg leg, Then then);  // the guest's act on that object

// The guest's puppet on this host, or null.
void* GuestBody();
// Puts the actor beside the guest, within its hand's reach. False when either did not read or it was not moved.
bool PutBesideGuest(void* actor);
// The guest is in, its join over, and this host's world settled.
bool GuestIn();

// What the guest said. Expect* forgets the last one.
bool Ready();
bool Back();
void ExpectPick();
bool PickSaid();
void ExpectRefusal();
int Refused();  // the reason of the refusal since, or -1

void Listen();           // the looks this host sends are noted from here on
void Run(Then begin);    // one tick: the guest's words, then the waiting step; `begin` while none waits
void Reset();

}  // namespace coop::dev::kerfur_colour_drill::detail::steps
