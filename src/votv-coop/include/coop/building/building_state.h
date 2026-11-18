// coop/building/building_state.h -- the host's walls and posters, born, changed and ended on every client
// (ReliableKind::BuildingState): the wire body of each op, its encoder, and the receive edge that assembles, decodes
// and bounds it.
//
// Every op is one blob of coop/net/blob_chunks, the whole op, header first, so a `destroy` is a one-chunk blob and the
// ops of one eid reach a client in the order the host sent them (one reliable lane). The header is
// {u8 op, u32 eid} and, for a birth and a state, u8 damagedSinceLoad, little-endian; then by op:
//   birth    1  WireKey key, WireClassName class, the record (save_record_wire::SerSave)
//   state    2  the record
//   destroy  3  nothing
//   mark     4  [dev] u8 step, u8 present, WireKey key, f32 health, f32 crack, f32 loc[3], f32 yaw, f32 scale[3]
// A WireKey is a u8 length and 31 bytes, a WireClassName a u8 length and 63 bytes. A join carries a piece's identity on
// BuildingSnapshot's `piece` and its state on a `state`; a birth after the join carries both. The host sends only while a
// client is ready, one seq counter for the whole kind; the client owns one Assembler. Wall and poster classes only: the
// seven names of IsFamilyName. A client-sent op is refused at the receive edge (client_authorship.h).

#pragma once

#include "coop/net/protocol.h"
#include "ue_wrap/actors/save_record.h"

#include <cstdint>
#include <string>
#include <vector>

namespace coop::building_state {

// One op as it came off the wire, after the bounds of Decode. Which fields are set follows the op.
struct Mark {
    uint8_t      step = 0;
    bool         present = false;  // the piece is expected to stand (else: to be gone)
    std::wstring key;
    float        health = 0.f;
    float        crack = 0.f;
    float        loc[3] = {};
    float        yaw = 0.f;
    float        scale[3] = {};
};

struct Decoded {
    uint8_t                         op = 0;
    uint32_t                        eid = 0;
    bool                            damaged = false;  // birth, state: the host's wall took damage since it loaded
    std::wstring                    key;              // birth
    std::wstring                    cls;              // birth
    ue_wrap::save_record::SaveRecord rec;             // birth, state
    Mark                            mark;             // mark
};

// Whether `name` is one of the seven wall and poster classes: customWall_C, customWall_unfinished_C,
// customWall_wetConcrete_C, customWall_rad_C, poster_C, poster_c_C, poster_treehouse_C.
bool IsFamilyName(const std::wstring& name);
inline constexpr size_t kFamilyCount = 7;
const wchar_t* FamilyName(size_t index);  // the names above, in order; null past kFamilyCount

// The wall classes that carry health (a negative one is refused).
bool IsHealthWallName(const std::wstring& name);

// ---- the host's encoders ----
// False when the op cannot be written: a key or class a wire field cannot hold, or a class outside the family.
bool EncodeBirth(uint32_t eid, bool damaged, const std::wstring& key, const std::wstring& cls,
                 const ue_wrap::save_record::SaveRecord& rec, std::vector<uint8_t>& out);
bool EncodeState(uint32_t eid, bool damaged, const ue_wrap::save_record::SaveRecord& rec, std::vector<uint8_t>& out);
void EncodeDestroy(uint32_t eid, std::vector<uint8_t>& out);
bool EncodeMark(uint32_t eid, const Mark& mark, std::vector<uint8_t>& out);

// The receive edge's judge on a whole op, before any field is used: the op is one of the four, the eid is in the host's
// element range, a class is exactly one of the seven, a key is one a piece can carry, a birth's header key and class equal
// its record's, the record's transform is finite with its location within kMaxCoord and its scale components in (0, 100]
// (a sanity bound: the measured walls are 2/0.2/1 and the posters 1), every float of the record is finite and a wall's
// health is not negative, the record has no signal rows, and no byte is left over. The sender, and `mark` only while the
// drill is on, are judged by OnChunk. False, and `why` naming the first bound missed; otherwise `out` is the op.
bool Decode(const std::vector<uint8_t>& blob, Decoded& out, const char*& why);

// What the lane that acts on an op registers; each is called on the game thread with an op already bounded.
using ReceiveFn = void (*)(const Decoded& op);
// birth, state and destroy go to the receiver (building_apply).
void SetReceiver(ReceiveFn fn);
// mark goes to the drill's receiver, registered by the drill itself.
void SetMarkReceiver(ReceiveFn fn);

// CLIENT: one chunk of a BuildingState blob arrived. Assembles, judges the sender, decodes and hands a whole op over.
void OnChunk(const coop::net::BlobChunkPayload& chunk, int senderPeerSlot);

// The session ended or the world changed: the half-assembled blobs go.
void Clear();

}  // namespace coop::building_state
