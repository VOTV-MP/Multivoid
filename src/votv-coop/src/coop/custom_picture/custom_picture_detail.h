// coop/custom_picture/custom_picture_detail.h -- what the custom picture kind's files share (see
// coop/custom_picture/custom_picture.h): the id of a picture, the host's picture table as a client holds it and the
// textures it holds.
// Private to coop/custom_picture. Game thread unless a member says otherwise.

#pragma once

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/content_kind.h"
#include "coop/net/protocol.h"
#include "coop/custom_picture/custom_picture.h"
#include "coop/custom_picture/custom_picture_dev.h"
#include "ue_wrap/actors/main_gamemode_pictures.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

namespace coop::custom_picture {

// A picture's id: the SHA-256 of its bytes.
using Id = coop::content_fetch::Id;
using coop::content_fetch::kIdBytes;

// The kind's number to coop/content_fetch, on the wire too.
inline constexpr uint8_t kFileKind = static_cast<uint8_t>(coop::content_policy::Kind::Pictures);

// An id's first 8 bytes.
using Key = uint64_t;

// The id's first 8 bytes, big-endian: the 16 hex digits of the `mv_` name a client lists the picture under.
inline Key PrefixOf(const Id& id) {
    Key k = 0;
    for (int i = 0; i < 8; ++i) k = (k << 8) | id[static_cast<size_t>(i)];
    return k;
}

using IdHash = coop::content_fetch::IdHash;

// A set of ids: what a probe of references fills once, and is then asked of.
using IdSet = std::unordered_set<Id, IdHash>;

// Whether the [dev] picture drill is armed on this peer (custom_picture_dev Arm): the gate's last decision per piece and the counters
// only the drill reads are kept while it is. One byte, read once per paint, per send and per pick. Game thread.
inline bool g_drillArmed = false;

// The lane's events for the drill's watcher (custom_picture_dev.h): one pointer test while the drill is not armed. Game thread.
namespace dev {
void Emit(Event event, const char* what);
// The store evicted `id` (its pictures' oldest unreferenced one) to hold another; `referenced` is the probe's answer for it at that
// moment. Kept for LastEvicted and emitted as Event::Evicted, only while the drill is armed.
void Evicted(const custom_picture::Id& id, bool referenced);
}

// The picture drill's reds: developer knobs (never set in play), each disabling exactly one check of a client. Read once at Install
// (Prime, game thread), so the net thread and the bulk worker read a settled value.
namespace red {
bool GateOff();       // custom_picture_gate.cpp: the paint gate neither swaps nor cancels
bool ReappendOff();   // custom_picture_store.cpp: the importAssets POST does not list the held pictures again
void Prime();
}  // namespace red

// A refusal of what the host sent or what a peer asked, for the lane's tally (said once per window, summed). `why` is a static
// string; `slot` is the sender (the host is slot 0). Game thread.
void NoteRefusal(uint8_t slot, const char* why);

// CLIENT: one row of the host's picture table (PictureId), its way and length checked (custom_picture_rows). The row's
// own rules (list, name, size, the table's cap and the id's first 8 bytes) are judged there; a row that breaks one is
// refused, tallied.
void OnPictureId(const coop::net::PictureIdPayload& p);

// ---- custom_picture_names (a piece's name) and custom_picture_rows read each other through these ----
// A name held for a copy not bound yet (a state of the picture name family, held by prop_act_state) names a row of its id in any
// list: those ids join `into`, read through prop_act_state::ForEachHeld.
void HeldReferenced(IdSet& into);
// Every id a piece names a row of: the indexed pieces' and the held names'. What the table's eviction and the offer window ask.
void Referenced(IdSet& into);
// The boot selftest of the name family: the judge's resolution, the record judge, the held names a table's eviction keeps.
void SelfTestFamily(const std::function<void(bool, const char*)>& check);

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
    Evicted,     // a row of a new (list, name), taken in the place of the oldest row no piece references
    Same,        // the very row held already
    Full,        // kMaxRows rows are held, every one referenced by a piece (or no probe said otherwise), and this is not one of them
    Collides,    // another row's id has the same first 8 bytes as this id and is not it
};
// Fills `into` with the ids a piece references (an indexed piece's, or a held name for a copy not bound yet): built ONCE per
// Take, so a full table makes room only by dropping the oldest row whose id is not in it, found by a plain scan.
using ReferencedFn = void (*)(IdSet& into);
// `replaced`, when given, receives the id a Replaced row had; `evicted`, the id of the row an Evicted row took the place of.
// With no `referenced` probe a full table evicts nothing (fail closed).
Took Take(const Row& row, Id* replaced = nullptr, ReferencedFn referenced = nullptr, Id* evicted = nullptr);

// The row held for (list, name); the name compares without regard to case, as the game's own FName compare does. False when none.
bool Find(List list, const std::wstring& name, Row& out);
// Whether any row holds this id.
bool IdListed(const Id& id);
// The ids of the rows named `name` in any list (the name compares without regard to case): a held name does not know its list.
void IdsNamed(const std::wstring& name, IdSet& into);
// Every row, in the order the first of each arrived.
const std::vector<Row>& Rows();
size_t Count();

// The first row of `list` whose id's first 8 bytes are `prefix`: the host's name for a picture a client lists as `mv_<16 hex>`.
bool FindByPrefix(List list, Key prefix, Row& out);
// Whether `name` is `mv_` and 16 hex digits, and those digits' value: the name the store lists a held picture under.
bool ParseMvName(const std::wstring& name, Key& prefix);

// A world change: the table goes.
void Clear();

void SelfTest(const std::function<void(bool, const char*)>& check);

}  // namespace names

// ---- custom_picture_gate: the paint gate of a client's pieces ----
namespace gate {

// Each tick: the watches are installed and settled on the first runs, and at most 16 indexed pieces are repainted. Game thread.
void Tick();

// The picture of `id` landed: every piece that shows it is repainted (through the gate, a tick later).
void OnLanded(const Id& id);
// What a piece may show changed (the content policy): every indexed piece is repainted.
void RepaintAll();

// The ids the indexed pieces name a row of: the store's probe for an id it may evict, once per Take.
void ReferencedIds(IdSet& into);

// The index, by piece pointer: a piece's kind, list and the host's name it holds, and its internal index (a delete event for another
// index is a successor's at the same address). Removed when the piece dies.
void Note(void* piece, int kind, names::List list, const std::wstring& name, int32_t index = -1);
void Forget(void* piece);
size_t Indexed();
size_t RepaintsQueued();
// The host's name the index holds for `piece` (empty when the piece names none). False when the piece is not indexed.
bool NameOf(void* piece, std::wstring& out);

// What the gate's PRE last decided for `piece` (dev reads it; nothing in the lane does): Hide, Cancel, Swap, or Run (the body ran
// untouched). None when the piece is not indexed or none of its paints has run through PRE yet.
enum class Decision : uint8_t { None, Hide, Cancel, Run, Swap };
Decision LastDecisionOf(void* piece);

// A world change: the index, the frames, the queue and the classes' defaults go.
void OnWorldChange();

void SelfTest(const std::function<void(bool, const char*)>& check);

}  // namespace gate

// ---- custom_picture_host: what the host has encoded and announced ----
namespace host {

using BytesPtr = coop::net::bulk::BytesPtr;

// The host keeps the encoded bytes of at most this many pictures; a Want is answered from them.
inline constexpr size_t kCacheMax = 32;

// The picture of `id` is announced: its bytes are kept. Past kCacheMax the oldest COLD entry (no piece of the host's shows it) is
// forgotten, a warm one only when all are, and never one on its way to a slot. Game thread.
void Offer(const Id& id, BytesPtr bytes);
// The bytes of an announced id, null for one the host never announced (or no longer keeps).
BytesPtr BytesOf(const Id& id);
size_t Cached();
// Whether a joiner would be offered a picture: a warm row stands (a cold one is kept for a Want and a re-paint, not sent). This
// is the host's offer for the server list (coop/content_policy/host_offer); the host notifies when it may have changed.
bool HasOffer();
// Whether every picture the host's pieces name has been announced: the world swept and nothing left to encode. A peer that
// is not a running host announces none, so it is true there.
bool AllAnnounced();
// [dev] The picture drill's hold: at most this many more readbacks begin (SIZE_MAX: no limit, the value at boot). Game thread.
void HoldReadbacks(size_t readbacks);

// Whether the host has a row for (list, name), warm or cold: a picture the host shows, or showed and still keeps. A string
// compare on the name (without regard to case); no FName is made for a name the host does not have. Game thread.
bool IsAnnounced(names::List list, const std::wstring& name);
// The id the host announced (or announced and kept) for (list, name). False when it has no row of that name.
bool IdOf(names::List list, const std::wstring& name, Id& out);

// ---- custom_picture_cache holds the announced table and the bytes; custom_picture_host reads and edits them through these ----

// Whether a slot is being served the id, so that its bytes stay (coop/content_fetch's IsServing). The selftests put their
// own answer in its place; null puts the module's back.
using ServingFn = bool (*)(const Id& id);
void SetServingProbe(ServingFn fn);

// One announced picture: its row, the FName its list holds it under, and whether no piece names it (kept for a Want and a
// re-paint, not sent to a joiner).
struct Announced {
    names::Row                  row;
    ue_wrap::reflection::FName  fname{};
    bool                        cold = false;
    std::wstring                key;   // KeyOf(row.list, row.name), made once with the row
};
// A (list, name) as one string: the list's digit, then the name without regard to case (the game compares FNames so).
std::wstring KeyOf(names::List list, const std::wstring& name);
// The picture table, as announced, oldest first.
std::vector<Announced>& Rows();
Announced* RowOf(const std::wstring& key);
// Whether a row of any warmth names the id.
bool IdNamed(const Id& id);
// The row of `key` goes, and its bytes unless another row has the same id.
void EraseRow(const std::wstring& key);
// The oldest cold row goes to make room for a new one, and its bytes with it unless another row names them. A row whose bytes are
// on their way to a slot stays. False when no cold row can go.
bool EvictColdRow();
// The bytes of `id` leave the cache.
void EraseCache(const Id& id);
// The cache and the table go (a world change).
void ClearCache();
void SelfTestCache(const std::function<void(bool, const char*)>& check);
// custom_picture_host: the oldest waiting keys are asked again while there is room (the cache calls it as room comes).
void DrainWaiting();

// The host's picture work, each tick (a no-op on a client): the session-start sweep once the host's world has settled, the
// finished encodes drained and announced, and the next queued picture read back (one a frame, one encode in flight).
void Tick();
// A picker's pick landed on `piece`: its picture goes to the head of the queue.
void OnPick(void* piece);
// A joiner's world is ready: it is sent every warm row announced so far (its save has the pieces; the rows and bytes follow).
void OnPeerWorldReady(int slot);

// A world change: the cache, the queue, the announced rows and the encode in flight go.
void Clear();

void SelfTest(const std::function<void(bool, const char*)>& check);

}  // namespace host

// ---- custom_picture_forge: the [dev] picture_forge knob, a host that forges exactly one thing (default off; none on a client) ----
namespace forge {

using BytesPtr = coop::net::bulk::BytesPtr;

enum class Mode : uint8_t { Off, Begin, Wrongid, Ihdr, Bomb, Filter, Rows, Ids };
Mode ModeNow();   // the knob, read once

// HOST, from SendRow: `out` is the row to send for `row` (forged once per id, the same when it repeats); false: send none. The forge
// also queues what it announces beyond the row (rows, ids) for Tick, and streams a begin's picture.
bool Row(const names::Row& row, int slot, names::Row& out);
// HOST, from host::BytesOf: the forged bytes a Want for `id` is answered with; null for an id the forge does not answer.
BytesPtr BytesOf(const Id& id);
// HOST, each tick: the queued extra rows are sent, a few a tick.
void Tick();
// A world change.
void Clear();

}  // namespace forge

// ---- custom_picture_uses: which pictures the host's live pieces name ----
namespace uses {

// `piece` (at internal index `index`; -1 when unknown) now names `key` (empty: no picture). True, and the key in `retired`, when
// that was the last piece of another key. A piece that already names `key` is no second use; with an `index` it takes it.
bool Move(void* piece, const std::wstring& key, std::wstring& retired, int32_t index = -1);
// Whether `piece` is entered under this internal index: a delete event for another index is its successor's at the same address.
bool EnteredAt(void* piece, int32_t index);
// The pieces that name `key`, and the pieces entered at all.
size_t Count(const std::wstring& key);
size_t Pieces();
// A world change.
void Clear();

void SelfTest(const std::function<void(bool, const char*)>& check);

}  // namespace uses

// ---- custom_picture_store: the textures a client holds ----
namespace store {

// The most ids held at once: 4 MiB each at the largest side, 128 MiB in all.
inline constexpr size_t kMaxHeld = kMaxHeldPictures;

enum class Took : uint8_t {
    Held,      // the texture is rooted and held under its id
    Present,   // the id is held already: nothing changed (the append is idempotent by the full id)
    Full,      // all kMaxHeld ids are referenced by a piece: not held now, and the id stays named (a full store is no refusal)
    Failed,    // the texture could not be rooted or its name made, or another held id shares its name: refused
};

// The made texture `texture` of the picture `id` is rooted against collection and held: the oldest held id no piece
// references is evicted (off the lists, then unrooted) when kMaxHeld are held. Game thread.
Took Take(const Id& id, void* texture);

bool Has(const Id& id);

// The texture a held picture is held as, null for an id that is not held. The store owns it: the caller keeps no pointer across ticks.
void* TextureOf(const Id& id);

// The FName a held picture is listed under (`mv_<16 hex>`). False when the id is not held.
bool NameOf(const Id& id, ue_wrap::reflection::FName& out);

// How an id stands against what is held: Held is that very id; Collides is another held id with the same first 8 bytes (the
// `mv_` name could not tell the two apart).
enum class Standing : uint8_t { Free, Held, Collides };
Standing StandingOf(const Id& id);

// The held picture is listed in `list`: its texture and its `mv_<16 hex>` name are appended to the game mode's arrays, unless
// they are there (idempotent), and listed again after every importAssets, which clears them. False when the id is not held
// or the append did not land.
bool Enlist(const Id& id, ue_wrap::main_gamemode_pictures::List list);

// The ids the pieces reference (the paint gate's index), filled once per Take: an id none does is evictable. With no probe set
// nothing can be known unreferenced, so nothing is evicted (fail closed).
using ReferencedFn = void (*)(IdSet& into);
void SetReferencedProbe(ReferencedFn fn);

size_t HeldCount();

// Every held picture goes off the lists and is unrooted, and its id is named again (a later ask may fetch it). For a policy
// that stopped showing pictures. Game thread.
void DropAll();

// A world change: every held picture is unrooted and dropped. The game mode that listed them goes with the world, so the
// lists are not touched.
void Clear();

void SelfTest(const std::function<void(bool, const char*)>& check);

}  // namespace store

}  // namespace coop::custom_picture
