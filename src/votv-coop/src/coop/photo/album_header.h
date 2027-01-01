// coop/photo/album_header.h -- the bytes the host's own encoder puts before the scan of a picture of the album's size.
// A guest's picture is taken only when it begins with exactly these, so its tables and dimensions are the camera's and it
// differs from one of the host's own in its scan alone. No table is pinned in our code. Private to coop/photo.

#pragma once

#include <cstddef>
#include <cstdint>

namespace coop::album_header {

enum class State : uint8_t { NotMade, Ready, Failed };

// Makes and publishes the header, once per process; a later call does nothing. Game thread.
void Make();

State Now();  // any thread

// True when `jpeg` begins with the published header; false while there is none. Any thread.
bool Matches(const uint8_t* jpeg, size_t len);

// True when `jpeg` walks as one picture of the album's size, in the layout the game's encoder writes, of at most `bound`
// bytes: what either side holds a picture to before anything decodes it. Any thread.
bool Walks(const uint8_t* jpeg, size_t len, uint32_t bound);

}  // namespace coop::album_header
