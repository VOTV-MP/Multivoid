// coop/object_content/kinds/custom_picture_detail.h -- what the custom picture kind's files share (see
// coop/object_content/kinds/custom_picture.h): the id of a picture and the table of the asks a client has outstanding.
// Private to coop/object_content/kinds. Game thread unless a member says otherwise.

#pragma once

#include "coop/object_content/content_adapter.h"
#include "ue_wrap/actors/main_gamemode_pictures.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace coop::object_content::custom_picture {

// A picture's id: the SHA-256 of its bytes.
using Id = std::array<uint8_t, kIdBytes>;

// The key a stream of the picture is meta-tagged with: the id's first 8 bytes, big-endian (so the 16 hex digits of the key
// are the first 16 hex digits of the id, and of the `mv_` name a client lists the picture under).
inline Key PrefixOf(const Id& id) {
    Key k = 0;
    for (int i = 0; i < 8; ++i) k = (k << 8) | id[static_cast<size_t>(i)];
    return k;
}

struct IdHash {
    size_t operator()(const Id& id) const { return static_cast<size_t>(PrefixOf(id) * 0x9E3779B97F4A7C15ull); }
};

// ---- custom_picture_want: the asks a client has outstanding ----
namespace want {

// The most asks held at once: an ask is a name the host announced, and a client keeps at most 256 of those.
inline constexpr size_t kMaxWants = 256;

enum class Added : uint8_t {
    New,        // the ask is held now
    Known,      // this id is already asked for, or its bytes are on their way
    Collides,   // another id with the same first 8 bytes is held: the stream's key could not tell them apart
    Full,       // kMaxWants asks are held
};

// An ask for `id`, whose bytes the host announced as `bytes` long. A client asks for an id once; the ask ends at End, at a
// world change, or never (an ask the host never answers is held until the world goes).
Added Add(const Id& id, uint32_t bytes);

// NET THREAD, under the receiver's table lock (no log, no engine object): whether a stream tagged `key`, `totalBytes` long,
// is the answer to an ask not yet answered. If so the ask is CONSUMED (a second stream for it is refused) and `expected`
// carries the id it asked for, the generation it was asked in and `set`. A stream longer than the host announced is refused
// and consumes nothing; so is every stream with no ask. Any thread.
bool Admit(Key key, uint32_t totalBytes, Expected& expected);

// The ask has ended (its picture landed, or its stream failed), unless a world change has ended it already: `generation` is
// the one the stream was admitted in.
void End(const Id& id, uint32_t generation);

// A world change: every ask goes, and what was admitted before it is a past generation's. Any thread reads Current.
void Clear();
uint32_t Generation();
bool Current(uint32_t generation);

size_t Count();

// The streams refused at Admit since the last call, for the lane's refusal tally (game thread). Any thread counts.
uint32_t TakeRefused();

void SelfTest(const std::function<void(bool, const char*)>& check);

}  // namespace want

// ---- custom_picture_store: the textures a client holds ----
namespace store {

// The most ids held at once (4 MiB each at the largest side, 128 MiB in all), and the most refused ids remembered.
inline constexpr size_t kMaxHeld = 32;
inline constexpr size_t kMaxTombstones = 64;

enum class Took : uint8_t {
    Held,      // the texture is rooted and held under its id
    Present,   // the id is held already: nothing changed (the append is idempotent by the full id)
    Full,      // all kMaxHeld ids are referenced by a piece: the id is refused
    Failed,    // the texture could not be rooted or its name made: the id is refused
};

// The made texture `texture` of the picture `id` is rooted against collection and held: the oldest held id no piece
// references is evicted (off the lists, then unrooted) when kMaxHeld are held. Refused ids (Full, Failed) are tombstoned.
// Game thread.
Took Take(const Id& id, void* texture);

bool Has(const Id& id);

// The held picture is listed in `list`: its texture and its `mv_<16 hex>` name are appended to the game mode's arrays, unless
// they are there (idempotent), and listed again after every importAssets, which clears them. False when the id is not held
// or the append did not land.
bool Enlist(const Id& id, ue_wrap::main_gamemode_pictures::List list);

// An id whose bytes failed or could not be held is refused for the session; at most kMaxTombstones are remembered, the
// oldest forgotten first.
void Refuse(const Id& id);
bool Refused(const Id& id);

// Whether a piece references the id (the paint gate's index): an id none does is evictable. With no probe set nothing is
// referenced.
using ReferencedFn = bool (*)(const Id& id);
void SetReferencedProbe(ReferencedFn fn);

size_t HeldCount();

// A world change: every held picture is unrooted and dropped and the tombstones go. The game mode that listed them goes
// with the world, so the lists are not touched.
void Clear();

void SelfTest(const std::function<void(bool, const char*)>& check);

}  // namespace store

}  // namespace coop::object_content::custom_picture
