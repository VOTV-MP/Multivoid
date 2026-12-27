// coop/dev/build_place_drill_detail.h -- the build place drill's private seam between its files (src tree, not include/): the
// guest's half, build_place_drill_guest.cpp, and what both read; see coop/dev/build_place_drill.h.

#pragma once

#include "roll_drill_detail.h"  // the two peers' reads and acts: the stand, the aim, the hands

#include "ue_wrap/core/types.h"

#include <string>
#include <vector>

namespace coop::dev::build_place_drill::detail {

std::string GuestRun(int n, const std::string& command);

bool Pieces(std::vector<void*>& out);  // every live building piece; false when the world could not be walked
int  LooseNails();                     // the nails lying about as items, the ones in a hand left out
bool CustomContentOn();                 // this machine's Custom Content rule, saved and running, set on: the builder asks for it
bool ReadFloat(void* obj, const wchar_t* name, float& out);

}  // namespace coop::dev::build_place_drill::detail
