// coop/custom_picture/custom_picture_dev.h -- what the [dev] picture drill reads of the custom picture kind: the host's
// table as a client holds it, what the store holds, and what the host has announced. Reads, game thread; nothing here
// changes the kind's state but HoldReadbacks, the drill's one hand on the host. The drill (coop/dev/picture_drill*.cpp) is the
// only reader.
//
// A list is the `ue_wrap::main_gamemode_pictures::List` value as a byte (0 posters, 1 rugs, 2 flags, 3..6 the frames H, S, V, T).

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::custom_picture::dev {

using Id = std::array<uint8_t, 32>;   // the SHA-256 of a picture's bytes

// One row of the host's picture table, as a client holds it.
struct Row {
    uint8_t      list = 0;
    std::wstring name;
    Id           id{};
    uint32_t     bytes = 0;
};

// The drill's arm and its end: while armed the paint gate keeps its last decision per piece and the lane counts the client's own
// picks refused; the readers below say 0 or "none" otherwise. The asking's counts are coop/content_fetch's. Game thread.
void Arm(bool on);

// ---- the lane's events, while armed (the hostile arm judges at them) ----

// Tally: a refusal the lane tallies (`what` is its text). Row: one picture table row was taken or turned away (`what`: added, replaced,
// evicted, same, full or collides). Failed: an ask's stream ended without landing, or its picture could not be held (`what` is the
// rule or the reason). Held: a picture was made a texture and held. Evicted: the store dropped a held picture to hold another
// (`what`: "referenced" or "unreferenced", the lane's own answer for the dropped id; the id is LastEvicted's); it comes before the
// Held of the picture that took its place. All on the game thread, after the lane's own handling.
enum class Event : uint8_t { Tally, Row, Failed, Held, Evicted };
using EventFn = void (*)(Event event, const char* what);
// The one watcher (null: none); Arm(false) clears it.
void Watch(EventFn fn);

// The bounds the hostile arm holds the lane to: the table's rows and the held pictures (the lane's own constants, asserted equal).
inline constexpr size_t kRowBound = 256;
inline constexpr size_t kHeldBound = 32;
size_t RowCount();
size_t HeldCount();
// The id the last Evicted event dropped, and the lane's answer for it. False before the first eviction of this armed life.
bool LastEvicted(Id& out, bool& referenced);

// What the forging host (the picture_forge knob) announces beyond a real row: this many rows nothing names, or this many pictures
// for pieces the drill places under ForgedName(k), k below kForgedIds.
inline constexpr size_t kForgedRows = 300;
inline constexpr size_t kForgedIds = 40;
std::wstring ForgedName(size_t k);

// ---- CLIENT ----

// The row the host announced for (list, name); the name compares without regard to case. False when none.
bool RowOf(uint8_t list, const std::wstring& name, Row& out);
// The rows in the order the first of each arrived; false past the last.
bool RowAt(size_t index, Row& out);

// Whether the picture of `id` is held, the texture it is held as (null when not held) and the `mv_` name it is listed under.
bool Held(const Id& id);
void* HeldTexture(const Id& id);
bool MvName(const Id& id, std::wstring& out);

// Pieces waiting for the gate's repaint of a landed picture.
size_t RepaintsQueued();
// The host's name the paint gate holds for `piece` (empty for none): the piece has been through the gate's paint under it. False
// when the gate has not indexed the piece.
bool Gated(void* piece, std::wstring& name);
// What the gate's PRE last decided for `piece`: "hide", "cancel", "swap", "run" (the body ran untouched) or "none" (not indexed).
const char* LastGateDecision(void* piece);

// The asks outstanding (sent, not landed), the files wanted and not yet asked, the Wants that left this client, and the host's
// denials that ended an ask.
size_t Outstanding();
size_t Waiting();
uint32_t WantsSent();
uint32_t DenialsTaken();

// ---- HOST ----

// The host begins at most `readbacks` more pictures until it is called again (SIZE_MAX: no limit, the value at boot and after
// Arm(false)). Game thread.
void HoldReadbacks(size_t readbacks);

// Whether the host has a row for (list, name): the picture it shows, or showed and still keeps; and the id it announced for it.
bool Announced(uint8_t list, const std::wstring& name);
bool AnnouncedId(uint8_t list, const std::wstring& name, Id& out);
// The denials the host has decided to send (counted where it decides, so a denial the red withholds still counts).
uint32_t DenialsOwed();

}  // namespace coop::custom_picture::dev
