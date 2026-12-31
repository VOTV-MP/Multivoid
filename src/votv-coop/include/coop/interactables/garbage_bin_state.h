// coop/interactables/garbage_bin_state.h -- the message an open container's state travels as (GarbageBinState): what a
// state says, its bytes, and the strict read of them. The block of the kind in coop/net/protocol.h says the layout. Pure:
// no engine call, any thread.

#pragma once

#include "coop/net/protocol.h"
#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::garbage_bin_state {

inline constexpr size_t kMaxKeyChars = sizeof(coop::net::WireKey::data);   // a key is 1..31 chars

// A listed prop's place in its container's frame, as the host read it; not placed when the host holds it not attached to
// the container.
struct Place {
    bool placed = false;
    ue_wrap::FVector loc;
    ue_wrap::FRotator rot;
};

// Whether a place can be said: every value finite, and the location within kGarbageBinPlaceBoundCm on each axis.
bool Fits(const Place& at);

// A container's state as it travels: its flags, and the keys and places of the props its list holds. One that does not
// fit a key's 31 chars never reaches here (KeyOf), so a key is always 1..31 chars.
struct State {
    uint8_t flags = 0;
    size_t count = 0;                  // every live entry of the list, keyed or not
    std::vector<std::wstring> keys;    // the keyed ones, in the list's order
    std::vector<void*> actors;         // the same, as pointers
    std::vector<Place> places;         // the same, read when the state is sent; a missing one packs as not placed
};

// Empty when the state cannot be said: a key past what a body carries, or a count past a u16.
std::vector<uint8_t> Pack(const std::wstring& binKey, const State& st);

struct Body {
    std::wstring binKey;
    uint8_t flags = 0;
    std::vector<std::wstring> keys;
    std::vector<Place> places;         // one per key
};

// Strict: every length is read from the body and must add up to it exactly. False with `why` set.
bool Unpack(const std::vector<uint8_t>& b, Body& out, const char** why);

}  // namespace coop::garbage_bin_state
