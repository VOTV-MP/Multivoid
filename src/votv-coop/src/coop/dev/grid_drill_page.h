// coop/dev/grid_drill_page.h -- [dev] the grid drill's page arm, beside grid_drill.cpp: a client that stands at the
// base computer clicks a breaker on its page and walks away while the page's delay runs, which the host must take
// (the reach was judged at the click); a second click, made from out of reach, it must refuse. Src-local.

#pragma once

#include <cstdint>

namespace coop::dev::grid_drill {

enum class PageState : uint8_t {
    Running,
    Ended,  // the verdict was said: the DONE line, a FAIL or an ABANDONED
};

// One tick of the legs, from the client standing at the computer. Game thread.
PageState PageTick(void* player);

// The legs start again and a walk still running ends. Session end.
void PageReset();

}  // namespace coop::dev::grid_drill
