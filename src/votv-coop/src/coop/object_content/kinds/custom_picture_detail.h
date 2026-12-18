// coop/object_content/kinds/custom_picture_detail.h -- what the custom picture kind's files share (see
// coop/object_content/kinds/custom_picture.h): the id of a picture, the host's picture table as a client holds it, the table
// of the asks a client has outstanding, and the textures it holds.
// Private to coop/object_content/kinds. Game thread unless a member says otherwise.

#pragma once

#include "coop/net/protocol.h"
#include "coop/object_content/content_adapter.h"
#include "coop/object_content/kinds/custom_picture.h"
#include "coop/object_content/kinds/custom_picture_dev.h"
#include "ue_wrap/actors/main_gamemode_pictures.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_set>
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
bool IdcheckOff();    // custom_picture.cpp Format: the SHA-256 of the bytes is not compared with the id asked for
bool WantcheckOff();  // custom_picture_want.cpp Admit: a stream no ask names is admitted
void Prime();
}  // namespace red

// A refusal of what the host sent or what a peer asked, for the lane's tally (said once per window, summed). `why` is a static
// string; `slot` is the sender (the host is slot 0). Game thread.
void NoteRefusal(uint8_t slot, const char* why);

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

// An ask for `id`, whose bytes the host announced as `bytes` long. The ask ends at End, at the host's denial (Denied), or at a
// world change: every way the host ends a Want is on the wire. Game thread (it reads the store).
Added Add(const Id& id, uint32_t bytes);

// NET THREAD, under the receiver's table lock (no log, no engine object): whether a stream tagged `key`, `totalBytes` long,
// is the answer to an ask not yet answered. If so the ask is CONSUMED (a second stream for it is refused) and `expected`
// carries the id it asked for, the generation it was asked in and `set`. A stream longer than the host announced is refused
// and consumes nothing; so is every stream with no ask. Any thread.
bool Admit(Key key, uint32_t totalBytes, Expected& expected);

// The ask has ended (its picture landed, or its stream failed), unless a world change has ended it already: `generation` is
// the one the stream was admitted in. The transfer line counts it as done when `landed`, as failed when not.
void End(const Id& id, uint32_t generation, bool landed);

// The ask was never sent (the Want could not leave): it is forgotten and counted nowhere.
void Cancel(const Id& id);

// The host denied the Want (PictureDeny): the ask ends the way a cancelled one does (counted nowhere, the outstanding count drops)
// and the id leaves the queue. True when an ask that had not started streaming was ended; false for an id with no such ask,
// which the caller tallies. The id stays named: the paint gate may queue it again. Game thread.
bool Denied(const Id& id);

// The host announced this row again (a joiner's replay, a re-warmed key) while the ask for its id has not started streaming: the
// Want is sent again, since the first may have been refused or lost (the host's dedupe makes a duplicate free). Game thread.
void Reask(const Id& id);

// The asks go and what was admitted before is a past generation's (Any thread reads Current): at a world change, and when
// what the policy lets this client fetch changes. What waits to be asked is the world's alone (ClearQueued).
void Clear();
uint32_t Generation();
bool Current(uint32_t generation);

size_t Count();

// What the drill reads: the Wants that left this client (counted at the send), the host's denials this client took, and the denials
// the host owes (counted where it decides to send one). Game thread.
uint32_t WantsSent();
uint32_t DenialsTaken();
uint32_t DenialsOwed();

// The streams refused at Admit since the last call, for the lane's refusal tally (game thread). Any thread counts.
uint32_t TakeRefused();
// The rule the last of those refusals said (an unasked stream, one longer than announced, a second one for an ask), for the drill's
// Failed event. Never null.
const char* LastRefusalRule();

// ---- the client's Wants: paced, parked while the policy does not let a fetch go ----

// A client has at most this many Wants outstanding at once to its host, so at most this many decoded pictures are in flight
// (about 17 MiB at the largest side), whatever the game thread does (SHEET M1).
inline constexpr size_t kMaxOutstanding = 4;

// The picture of `id`, `bytes` long, is wanted: queued once, asked for by Pump when the policy lets a fetch go. `Withdraw`
// takes a queued id back (a row the host replaced). Game thread.
void Queue(const Id& id, uint32_t bytes);
void Withdraw(const Id& id);
size_t Queued();

// Each tick, on a client: while the policy lets a fetch go (MayFetch) and fewer than kMaxOutstanding asks are out, the next
// queued id is asked of the host. Game thread.
void Pump();

// The world is gone: what waited to be asked goes too.
void ClearQueued();

// What the transfer line shows: the ids asked for this session, how many landed and failed, and their announced bytes.
struct Counts {
    uint32_t asked = 0;
    uint32_t landed = 0;
    uint32_t failed = 0;
    uint64_t bytesAsked = 0;
    uint64_t bytesLanded = 0;
};
Counts CountsNow();

// ---- the host's answers ----

// At most this many streams of this kind are in flight to one slot, and at most this many Wants wait for one.
inline constexpr int kStreamsPerSlot = 2;
inline constexpr size_t kQueuePerSlot = 32;

// A slot may ask for an id it was sent already (it evicted the picture, or switched its policy off and on): the first answer of an
// id is free, a repeat costs a token from the slot's bucket, kRepeatBurst of them and one back every kRepeatRefillMs.
inline constexpr uint32_t kRepeatBurst = 8;
inline constexpr uint64_t kRepeatRefillMs = 30000;

// HOST: slot `slot` asks for `id`. Answered with the bytes the host's cache holds for it, to that slot alone. A Want for an id
// the host never announced, one past the slot's queue and a repeat with no token left are denied (PictureDeny) and tallied; one
// queued or in flight already is refused and tallied (its stream answers it). Game thread.
void OnWant(int slot, const Id& id);
// HOST: whether any slot's queue or in-flight stream names `id`: its cached bytes are not evicted meanwhile.
bool IsServing(const Id& id);
// HOST, each tick: each slot's queue is started, two streams at a time, under the lane's egress budget.
void ServeTick(uint64_t nowMs);
// HOST: the slot left: what it was owed and what it was sent go.
void OnPeerLeft(int slot);
// HOST: a world change.
void ClearServed();
// The Wants waiting for `slot`, and the streams in flight to it.
size_t ServedQueued(int slot);
int ServedInFlight(int slot);

void SelfTest(const std::function<void(bool, const char*)>& check);

}  // namespace want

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
// forgotten, a warm one only when all are, and never one a slot's queue or stream names. Game thread.
void Offer(const Id& id, BytesPtr bytes);
// The bytes of an announced id, null for one the host never announced (or no longer keeps).
BytesPtr BytesOf(const Id& id);
size_t Cached();
// Whether a joiner would be offered a picture: a warm row stands (a cold one is kept for a Want and a re-paint, not sent). This
// is the host's offer for the server list (coop/content_policy/host_offer); the host notifies when it may have changed.
bool HasOffer();

// Whether the host has a row for (list, name), warm or cold: a picture the host shows, or showed and still keeps. A string
// compare on the name (without regard to case); no FName is made for a name the host does not have. Game thread.
bool IsAnnounced(names::List list, const std::wstring& name);
// The id the host announced (or announced and kept) for (list, name). False when it has no row of that name.
bool IdOf(names::List list, const std::wstring& name, Id& out);

// ---- custom_picture_cache holds the announced table and the bytes; custom_picture_host reads and edits them through these ----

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
// The oldest cold row goes to make room for a new one, and its bytes with it unless another row names them or a slot's Want waits
// for them. False when no cold row can go.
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

// The most ids held at once (4 MiB each at the largest side, 128 MiB in all), and the most refused ids remembered: the
// PictureId row cap. A BOUND, not an invariant: a row replaced by refused ids leaves one tombstone each, so a full table forgets
// a tombstone no row names first and the oldest only when every one is named.
inline constexpr size_t kMaxHeld = kMaxHeldPictures;
inline constexpr size_t kMaxTombstones = 256;

enum class Took : uint8_t {
    Held,      // the texture is rooted and held under its id
    Present,   // the id is held already: nothing changed (the append is idempotent by the full id)
    Full,      // all kMaxHeld ids are referenced by a piece: not held now, and the id stays named (a full store is no refusal)
    Failed,    // the texture could not be rooted or its name made, or another held or refused id shares its name: refused
};

// The made texture `texture` of the picture `id` is rooted against collection and held: the oldest held id no piece
// references is evicted (off the lists, then unrooted) when kMaxHeld are held. A Failed id is tombstoned; a Full one is not.
// Game thread.
Took Take(const Id& id, void* texture);

bool Has(const Id& id);

// The texture a held picture is held as, null for an id that is not held. The store owns it: the caller keeps no pointer across ticks.
void* TextureOf(const Id& id);

// The FName a held picture is listed under (`mv_<16 hex>`). False when the id is not held.
bool NameOf(const Id& id, ue_wrap::reflection::FName& out);

// How an id stands against what is held and refused: Held and Refused are that very id; Collides is another id, held or
// refused, with the same first 8 bytes (the `mv_` name and the stream's key could not tell the two apart).
enum class Standing : uint8_t { Free, Held, Refused, Collides };
Standing StandingOf(const Id& id);

// The held picture is listed in `list`: its texture and its `mv_<16 hex>` name are appended to the game mode's arrays, unless
// they are there (idempotent), and listed again after every importAssets, which clears them. False when the id is not held
// or the append did not land.
bool Enlist(const Id& id, ue_wrap::main_gamemode_pictures::List list);

// An id whose bytes failed or could not be held is refused for the session; at most kMaxTombstones are remembered, one no row
// names forgotten first, else the oldest.
void Refuse(const Id& id);
bool Refused(const Id& id);

// The ids the pieces reference (the paint gate's index), filled once per Take: an id none does is evictable. With no probe set
// nothing can be known unreferenced, so nothing is evicted (fail closed).
using ReferencedFn = void (*)(IdSet& into);
void SetReferencedProbe(ReferencedFn fn);

size_t HeldCount();

// Every held picture goes off the lists and is unrooted, and its id is named again (a later Want may fetch it); the refused ids
// stay refused. For a policy that stopped showing pictures. Game thread.
void DropAll();

// A world change: every held picture is unrooted and dropped and the tombstones go. The game mode that listed them goes
// with the world, so the lists are not touched.
void Clear();

void SelfTest(const std::function<void(bool, const char*)>& check);

}  // namespace store

}  // namespace coop::object_content::custom_picture
