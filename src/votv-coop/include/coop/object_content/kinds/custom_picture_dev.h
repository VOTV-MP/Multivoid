// coop/object_content/kinds/custom_picture_dev.h -- what the [dev] picture drill reads of the custom picture kind: the host's
// table as a client holds it, what the store holds, and what the host has announced. Reads only, game thread; nothing here
// changes the kind's state. The drill (coop/dev/picture_drill*.cpp) is the only reader.
//
// A list is the `ue_wrap::main_gamemode_pictures::List` value as a byte (0 posters, 1 rugs, 2 flags, 3..6 the frames H, S, V, T).

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::object_content::custom_picture::dev {

using Id = std::array<uint8_t, 32>;   // the SHA-256 of a picture's bytes

// One row of the host's picture table, as a client holds it.
struct Row {
    uint8_t      list = 0;
    std::wstring name;
    Id           id{};
    uint32_t     bytes = 0;
};

// ---- CLIENT ----

// The rows in the order the first of each arrived; false past the last.
bool RowAt(size_t index, Row& out);

// Whether the picture of `id` is held, the texture it is held as (null when not held) and the `mv_` name it is listed under.
bool Held(const Id& id);
void* HeldTexture(const Id& id);
bool MvName(const Id& id, std::wstring& out);

// Pieces waiting for the gate's repaint of a landed picture.
size_t RepaintsQueued();

// ---- HOST ----

// Whether the host has a row for (list, name): the picture it shows, or showed and still keeps.
bool Announced(uint8_t list, const std::wstring& name);

}  // namespace coop::object_content::custom_picture::dev
