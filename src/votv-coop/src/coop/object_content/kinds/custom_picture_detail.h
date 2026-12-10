// coop/object_content/kinds/custom_picture_detail.h -- what the custom picture kind's files share (see
// coop/object_content/kinds/custom_picture.h): the id of a picture, the host's picture table as a client holds it, the table
// of the asks a client has outstanding, and the textures it holds.
// Private to coop/object_content/kinds. Game thread unless a member says otherwise.

#pragma once

#include "coop/net/protocol.h"
#include "coop/object_content/content_adapter.h"
#include "ue_wrap/actors/main_gamemode_pictures.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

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

// A refusal of what the host sent or what a peer asked, for the lane's tally (said once per window, summed). `why` is a static
// string; `slot` is the sender (the host is slot 0). Game thread.
void NoteRefusal(uint8_t slot, const char* why);

// ---- custom_picture_names: the host's picture table, as a client holds it ----
namespace names {

using List = ue_wrap::main_gamemode_pictures::List;

// A client keeps at most this many rows; a row of a (list, name) it already holds replaces it and costs no room.
inline constexpr size_t kMaxRows = 256;

// One row of the host's table: the picture the host shows under `name` in `list`, by its id.
struct Row {
    List         list = List::Posters;
    std::wstring name;        // as the host sent it: printable ASCII, 1 to 60 units, ending ".png"
    Id           id{};
    uint32_t     bytes = 0;   // the PNG's length
};

// The shape of a row off the wire (the rules of SHEET D2): the list is one of the seven, the name is NUL-padded with nothing
// after the padding began, 1 to 60 printable ASCII units without `\`, `/`, `:` or `..` and ending ".png" in any case, and
// the size is 1 to the most the host sends. Pure.
bool Decode(const coop::net::PictureIdPayload& p, Row& out);

enum class Took : uint8_t {
    Added,       // a row of a new (list, name)
    Replaced,    // a row of a (list, name) held already, with another id or size: the host's refresh
    Same,        // the very row held already
    Full,        // kMaxRows rows are held and this (list, name) is not one of them
    Collides,    // another row's id has the same first 8 bytes as this id and is not it
};
Took Take(const Row& row);

// The row held for (list, name); the name compares without regard to case, as the game's own FName compare does. False when none.
bool Find(List list, const std::wstring& name, Row& out);
// Every row, in the order the first of each arrived.
const std::vector<Row>& Rows();
size_t Count();

// A world change: the table goes.
void Clear();

void SelfTest(const std::function<void(bool, const char*)>& check);

}  // namespace names

// ---- custom_picture_want: the asks a client has outstanding ----
namespace want {

// The most asks held at once: an ask is a name the host announced, and a client keeps at most 256 of those.
inline constexpr size_t kMaxWants = 256;

enum class Added : uint8_t {
    New,        // the ask is held now
    Known,      // this id is already asked for, or its bytes are on their way
    Refused,    // this id is held already, or refused for the session: it is never asked for
    Collides,   // another id with the same first 8 bytes is asked for, held or refused: the key could not tell them apart
    Full,       // kMaxWants asks are held
};

// An ask for `id`, whose bytes the host announced as `bytes` long. A client asks for an id once; the ask ends at End, at a
// world change, or never (an ask the host never answers is held until the world goes). Game thread (it reads the store).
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

// The most ids held at once (4 MiB each at the largest side, 128 MiB in all), and the most refused ids remembered: the
// PictureId row cap, so no refused id is forgotten while a row can still name it.
inline constexpr size_t kMaxHeld = 32;
inline constexpr size_t kMaxTombstones = 256;

enum class Took : uint8_t {
    Held,      // the texture is rooted and held under its id
    Present,   // the id is held already: nothing changed (the append is idempotent by the full id)
    Full,      // all kMaxHeld ids are referenced by a piece: the id is refused
    Failed,    // the texture could not be rooted or its name made, or another held or refused id shares its name: refused
};

// The made texture `texture` of the picture `id` is rooted against collection and held: the oldest held id no piece
// references is evicted (off the lists, then unrooted) when kMaxHeld are held. Refused ids (Full, Failed) are tombstoned.
// Game thread.
Took Take(const Id& id, void* texture);

bool Has(const Id& id);

// How an id stands against what is held and refused: Held and Refused are that very id; Collides is another id, held or
// refused, with the same first 8 bytes (the `mv_` name and the stream's key could not tell the two apart).
enum class Standing : uint8_t { Free, Held, Refused, Collides };
Standing StandingOf(const Id& id);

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
