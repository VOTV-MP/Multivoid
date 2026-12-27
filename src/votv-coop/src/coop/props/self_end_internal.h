// coop/props/self_end_internal.h -- IMPLEMENTATION-PRIVATE (src tree, not include/): what coop/props/self_end's two
// halves share. The shared state (session, counts, the dev red) lives in self_end_host.cpp. Game thread.

#pragma once

#include "coop/props/self_end.h"

#include <cstdint>

namespace coop::self_end::detail {

void SetSession(coop::net::Session* session);
coop::net::Session* Session();
Counts& Tallies();
dev::Red Red();

// Whether this machine's screen shows `actor` now, by the impostor's own test: rendered in the last 5 s, or this
// player's camera within 5000 cm.
bool SeenHere(void* actor);

// The names of the watched functions the host's half also calls.
struct Bodies {
    const wchar_t* flareHit = nullptr;
    const wchar_t* cometHit = nullptr;
    const wchar_t* lithiumGraph = nullptr;
};

inline constexpr int32_t kLithiumBlastEntry = 70;   // the lithium graph's blast, after its own 0.2 s delay
inline constexpr int32_t kImpostorEndEntry = 2788;  // the impostor graph's end: its destroy alone

void InstallHost(const Bodies& bodies);  // the impostor watch and the prop-end subscription, once per process
void ResetShared();  // the session's end: the open questions, the counts, the dev red

}  // namespace coop::self_end::detail
