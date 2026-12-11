// coop/session/join_curtain_state.cpp -- see coop/session/join_curtain_state.h.

#include "coop/session/join_curtain_state.h"

#include <atomic>

namespace coop::join_curtain_state {
namespace {

// Written by the join's threads and read on the RENDER thread (the DX Present hook), so it is atomic, exactly
// like join_progress's phase. The curtain's two transitions off DismissRequested are compare-exchanges: a Show
// or Reset (plain stores) between the curtain's read and its exchange makes the exchange fail, and the newer
// state stands.
std::atomic<int> g_state{static_cast<int>(Request::Hidden)};

// Bumped by Show and Reset BEFORE they write g_state, so a reader that sees the new state sees the new count.
std::atomic<unsigned> g_generation{0};

}  // namespace

void Show() {
    g_generation.fetch_add(1, std::memory_order_release);
    g_state.store(static_cast<int>(Request::Shown), std::memory_order_release);
}

void BeginDismiss() {
    // Only from a raised cover; ignore a double-dismiss / not-shown.
    int expected = static_cast<int>(Request::Shown);
    g_state.compare_exchange_strong(expected, static_cast<int>(Request::DismissRequested),
                                    std::memory_order_release, std::memory_order_relaxed);
}

void Reset() {
    g_generation.fetch_add(1, std::memory_order_release);
    g_state.store(static_cast<int>(Request::Hidden), std::memory_order_release);
}

Request Get() {
    return static_cast<Request>(g_state.load(std::memory_order_acquire));
}

unsigned Generation() {
    return g_generation.load(std::memory_order_acquire);
}

void FadeDone() {
    int expected = static_cast<int>(Request::DismissRequested);
    g_state.compare_exchange_strong(expected, static_cast<int>(Request::Hidden),
                                    std::memory_order_release, std::memory_order_relaxed);
}

}  // namespace coop::join_curtain_state
