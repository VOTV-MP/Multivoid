// coop/session/join_curtain_state.cpp -- see coop/session/join_curtain_state.h.

#include "coop/session/join_curtain_state.h"

#include "ue_wrap/engine/world_identity.h"

#include <atomic>

namespace coop::join_curtain_state {
namespace {

// Written by the join's threads and read on the game thread, so it is atomic, exactly like join_progress's
// phase. The transitions off a state the writer read (DismissRequested, Leaving, and Reset's) are
// compare-exchanges: a Show between the read and the exchange makes the exchange fail, and the newer state
// stands.
std::atomic<int> g_state{static_cast<int>(Request::Hidden)};

// Bumped by Show, Reset and Leave BEFORE they write g_state, so a reader that sees the new state sees the new
// count.
std::atomic<unsigned> g_generation{0};

void Become(Request from, Request to) {
    int expected = static_cast<int>(from);
    g_state.compare_exchange_strong(expected, static_cast<int>(to), std::memory_order_release,
                                    std::memory_order_relaxed);
}

}  // namespace

void Show() {
    g_generation.fetch_add(1, std::memory_order_release);
    g_state.store(static_cast<int>(Request::Shown), std::memory_order_release);
}

void BeginDismiss() { Become(Request::Shown, Request::DismissRequested); }   // only from a raised cover

void Reset() {
    g_generation.fetch_add(1, std::memory_order_release);
    int expected = g_state.load(std::memory_order_acquire);
    while (expected != static_cast<int>(Request::Leaving) &&
           !g_state.compare_exchange_weak(expected, static_cast<int>(Request::Hidden), std::memory_order_release,
                                          std::memory_order_acquire)) {
    }
}

void Leave() {
    namespace WI = ue_wrap::world_identity;
    if (WI::Degraded() || WI::CurrentWorldKind() == WI::WorldKind::Other) return;
    g_generation.fetch_add(1, std::memory_order_release);
    g_state.store(static_cast<int>(Request::Leaving), std::memory_order_release);
}

void EndLeaving() { Become(Request::Leaving, Request::Hidden); }

Request Get() {
    return static_cast<Request>(g_state.load(std::memory_order_acquire));
}

unsigned Generation() {
    return g_generation.load(std::memory_order_acquire);
}

void FadeDone() { Become(Request::DismissRequested, Request::Hidden); }

}  // namespace coop::join_curtain_state
