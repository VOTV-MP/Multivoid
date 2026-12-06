// coop/object_content/kinds/custom_picture.h -- the custom picture kind of the object-content lane: the bytes of a picture
// the host shows from its own files (a frame, a poster, a rug, a flag), sent to a client that lacks it. The host names a
// picture by the SHA-256 of its bytes; a client asks for the ids it lacks (a Want), is sent each one, checks the bytes against
// the id it asked for, decodes them on the bulk worker and keeps the texture in a store that the game's own picture lists
// point at. A client never applies a stream it did not ask for.
//
// Files: custom_picture.cpp (the adapter the lane calls, the lifecycle), custom_picture_want.cpp (the asks a client has
// outstanding), custom_picture_store.cpp (the textures a client holds), custom_picture_detail.h (what they share).

#pragma once

#include "coop/object_content/content_adapter.h"

#include <cstdint>
#include <functional>

namespace coop::object_content::custom_picture {

// The kind's number in the picture meta.
inline constexpr Kind kKind = 4;

// Once at boot, from the lane's Install: the adapter. A host sends this kind nothing and a client admits only what it asked for.
void Install();

// Each game tick, from the lane's Tick: the refusals the net thread counted are said, once per window.
void Tick(uint64_t nowMs);

// The kind's pure cases, run by the lane's boot selftest: `check(ok, what)` is called once per case.
void SelfTest(const std::function<void(bool, const char*)>& check);

// The world the pictures named is gone: what this peer asked for and held of them goes.
void OnWorldChange();

}  // namespace coop::object_content::custom_picture
