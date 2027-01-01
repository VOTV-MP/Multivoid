// coop/dev/madness_drill_detail.h -- the madness drill's private seams between its two files (src tree, not include/); see
// coop/dev/madness_drill.h. madness_drill.cpp holds the event's stage and the play, join and return arms;
// madness_drill_shots.cpp the guest's shots and the shots arm.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstdint>
#include <string>

namespace coop::dev::madness_drill {

constexpr const wchar_t* kGrunt = L"prop_grunt_C";

// The event on this machine (madness_drill.cpp). Game thread.
void* Master();
void* ObjectOf(void* obj, const wchar_t* name);
int Kills();  // what the master's count shows, -1 while it has none
void* Nearest(const wchar_t* cls, const ue_wrap::FVector& at, float cm);

// The host's steps toward a running event (madness_drill.cpp). The drill's thread; false with a verdict said.
bool SendGuestAway();
bool Begin();
bool HostCounts();
bool GuestBegan();
bool GunsMatch();

// madness_drill_shots.cpp: the guest's three commands, and the host's arm.
std::string Ground();  // where the host's grunt may hang, in the gun's own free line: `ok <x> <y> <z>`
std::string Shoot(const std::string& args);  // `<eid> <x> <y> <z>`: the host's grunt and where it stands
std::string Fence(uint32_t token);
void Shots();

}  // namespace coop::dev::madness_drill
