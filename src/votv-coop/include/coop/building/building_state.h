// coop/building/building_state.h -- the host's walls, posters, rugs and nails, born, changed and ended on every client
// (ReliableKind::BuildingState): each op's wire body, its encoder, and the receive edge that bounds it.
// Every op is one blob of coop/net/blob_chunks, so one eid's ops arrive in the order sent: {u8 op, u32 eid} and, for a
// birth and a state, u8 damagedSinceLoad, little-endian; then by op:
//   birth    1  WireKey key, WireClassName class, the record (save_record_wire::SerSave), a nail's suffix
//   state    2  the record, a nail's suffix; for an id nothing holds it births the piece, as an add would
//   destroy  3  nothing
//   mark     4  [dev] u8 step, u8 present, WireKey key, f32 health, f32 crack, f32 loc[3], f32 yaw, f32 scale[3]
//   nailmark 5  [dev] u8 step, u32 nailEid, the nail's suffix, u8 nailed, u8 broken, u32 dropEid, f32 poseA[6], f32 poseB[6]
// A nail's suffix is {u32 eidA, u32 eidB, u32 parentEid, f32 relLoc[3], f32 relRot[3]}: the host element ids of its ends (0:
// no element) and of what it is attached to, and its transform relative to that. A WireKey is a u8 length and 31 bytes, a
// WireClassName a u8 length and 63 bytes. A join carries a piece's identity on BuildingSnapshot's `piece` and its state on
// a `state`, a birth after it both. Sent only while a client is ready; a client-sent op is refused (client_authorship.h).
// MTA sends one RPC per property (reference/mtasa-blue/Server/mods/deathmatch/logic/CStaticFunctionDefinitions.cpp:1832);
// a state is a whole record.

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

// What the host sends after a nail's record, read at the send: where the nail's two ends and its attachment are, as
// element ids, and the nail root's transform relative to what it is attached to.
struct NailSuffix {
    uint32_t eidA = 0;       // the host element id of actor_A, 0 when it is no element
    uint32_t eidB = 0;       // of actor_B
    uint32_t parentEid = 0;  // of the actor the nail is attached to, 0 when none or no element
    float    relLoc[3] = {};
    float    relRot[3] = {};  // pitch, yaw, roll
};

// [dev] op 5: what the host's nail is after a drill step, for the client to judge its copy against.
struct NailMark {
    uint8_t    step = 0;
    uint32_t   nailEid = 0;
    NailSuffix ends;
    uint8_t    nailed = 0;
    uint8_t    broken = 0;
    uint32_t   dropEid = 0;     // the host's nailDrop when an end was destroyed, else 0
    float      poseA[6] = {};   // location, rotation
    float      poseB[6] = {};
};

struct Decoded {
    uint8_t                         op = 0;
    uint32_t                        eid = 0;
    bool                            damaged = false;  // birth, state: the host's wall took damage since it loaded
    std::wstring                    key;              // birth
    std::wstring                    cls;              // birth
    ue_wrap::save_record::SaveRecord rec;             // birth, state
    bool                            hasSuffix = false;  // birth, state: the record is a nail's, and this follows it
    NailSuffix                      suffix;
    Mark                            mark;             // mark
    NailMark                        nailMark;         // nailmark
};

// Whether `name` is one of the eighteen wall, poster, rug, candle, faucet and nail classes: customWall_C, customWall_unfinished_C,
// customWall_wetConcrete_C, customWall_rad_C, poster_C, poster_c_C, poster_treehouse_C, rug_C, rug_c_C, candle_C, faucet_C, nail_C,
// nail_ax_C, nail_ax_super_C, nail_ball_C, nail_long_C, nail_super_C, nail_pin_C.
bool IsFamilyName(const std::wstring& name);
// Whether two class names are one: the engine keeps one spelling per name whatever the case it was asked in, so poster_C reads
// back as poster_c where the level's posters registered that spelling first (the drill's poster arm logs it). Case-blind,
// the whole length (a name with a NUL inside is not the name before it). The drill's red poster_case_off compares letter for
// letter.
bool SameClassName(const std::wstring& a, const wchar_t* b);
inline constexpr size_t kFamilyCount = 18;
const wchar_t* FamilyName(size_t index);  // the names above, in order; null past kFamilyCount

// The laid rug's classes: rug_C and the custom picture's rug_c_C. The plain one may read back as rug_c (SameClassName).
inline constexpr const wchar_t* kRugClasses[2] = {L"rug_C", L"rug_c_C"};
bool IsRugName(const std::wstring& name);
bool IsCandleName(const std::wstring& name);  // the laid candle, candle_C (coop/building/laid_candle)
bool IsFaucetName(const std::wstring& name);  // the garden faucet, faucet_C (coop/building/laid_faucet)

// Whether `name` is one of the seven nail classes (kNailClasses, the family's last seven names): a record of one carries the
// nail's suffix.
bool IsNailName(const std::wstring& name);

// Whether a nail record's end key can be named on the wire: empty or "None" (a pin to the world records one of them), or a
// key a piece can carry (a WireKey's data). The receive edge refuses a record that fails it, and the host checks it before it
// sends, so a nail no client would take is counted and said on the host.
bool NailEndKeyCarriable(const std::wstring& key);

// Whether a nail record's `broken` flag is set: the first of the three flags its getData writes (broken, static, nailed).
bool NailBroken(const ue_wrap::save_record::SaveRecord& rec);

// The wall classes that carry health (a negative one is refused).
inline constexpr const wchar_t* kHealthWallClasses[3] = {L"customWall_C", L"customWall_wetConcrete_C", L"customWall_rad_C"};
bool IsHealthWallName(const std::wstring& name);

// The nail classes: nail_C and its six subclasses. The family's tail reads this list, and so does the hit lane's class table.
inline constexpr const wchar_t* kNailClasses[7] = {L"nail_C",       L"nail_ax_C",    L"nail_ax_super_C", L"nail_ball_C",
                                                    L"nail_long_C", L"nail_super_C", L"nail_pin_C"};

// ---- the host's encoders ----
// False when the op cannot be written: a key or class a wire field cannot hold, a class outside the family, or a suffix
// that does not match the class (a nail takes one, nothing else does).
bool EncodeBirth(uint32_t eid, bool damaged, const std::wstring& key, const std::wstring& cls,
                 const ue_wrap::save_record::SaveRecord& rec, const NailSuffix* suffix, std::vector<uint8_t>& out);
bool EncodeState(uint32_t eid, bool damaged, const ue_wrap::save_record::SaveRecord& rec, const NailSuffix* suffix,
                 std::vector<uint8_t>& out);
void EncodeDestroy(uint32_t eid, std::vector<uint8_t>& out);
bool EncodeMark(uint32_t eid, const Mark& mark, std::vector<uint8_t>& out);
// [dev] op 5, headed by the nail's element id.
bool EncodeNailMark(const NailMark& mark, std::vector<uint8_t>& out);

// The receive edge's judge on a whole op, before any field is used: the op is one of the five, the eid is in the host's
// element range, a class is exactly one of the eighteen, a key is one a piece can carry, a birth's header key and class
// equal its record's, the record's transform is finite with its location within kMaxCoord and its scale components in
// (0, 100] (a sanity bound: the measured walls are 2/0.2/1, the posters and the nails 1), every float of the record is
// finite and a wall's health is not negative, the record has no signal rows, and no byte is left over. A nail's record
// holds exactly the four groups its getData writes (two end names, three flags, two pin locations, two pin rotations) and
// is followed by a suffix whose element ids are 0 or in the host's range and whose numbers are finite and in the world; a
// suffix after any other class, or a nail without one, is refused. A rug's record holds exactly the ints {type, skin} and
// the strings {an empty group, {name, file name}}, each text at most 255 units with no control character, and no other
// group. A candle's holds one float (its burn time), one int (its model) and one name (what the save says carries it);
// a faucet's one flag (its tap) and one name (the key of its hose).
// The sender, and the marks only while the drill is on,
// are judged by OnChunk. False, and `why` naming the first bound missed; otherwise `out` is the op.
bool Decode(const std::vector<uint8_t>& blob, Decoded& out, const char*& why);

// What the lane that acts on an op registers; each is called on the game thread with an op already bounded.
using ReceiveFn = void (*)(const Decoded& op);
// birth, state and destroy go to the receiver (building_apply).
void SetReceiver(ReceiveFn fn);
// mark and nailmark go to the drill's receiver, registered by the drill itself; the op says which it is.
void SetMarkReceiver(ReceiveFn fn);

// CLIENT: one chunk of a BuildingState blob arrived. Assembles, judges the sender, decodes and hands a whole op over.
void OnChunk(const coop::net::BlobChunkPayload& chunk, int senderPeerSlot);

// The session ended or the world changed: the half-assembled blobs go.
void Clear();

}  // namespace coop::building_state
