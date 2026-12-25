// coop/dev/buildmark_drill_detail.h -- what the build mark drill's two files share: the posted press and the read of a
// drawn text. A private header of coop/dev/buildmark_drill*.cpp. Game thread only.

#pragma once

#include "coop/dev/posted_click.h"

#include <string>

namespace coop::dev::buildmark_drill::detail {

// One drill's pointer and how far its press is.
struct Pointer {
    coop::dev::posted_click::Aim aim;
    int phase = 0;
};

enum class Press { Busy, Done, Failed };

// One press of `widget`, a step a tick: aimed, posted down, read pressed, released, the click handled. Done once the
// click has been handled to its end; Failed with `why` naming what stopped it (the run is INVALID).
Press Step(Pointer& pointer, void* widget, const char* what, const char*& why);

// What a text block reads now, in UTF-8. False when the read itself failed.
bool ReadText(void* widget, std::string& out);

}  // namespace coop::dev::buildmark_drill::detail
