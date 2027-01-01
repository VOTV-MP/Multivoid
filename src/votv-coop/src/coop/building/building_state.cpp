// coop/building/building_state.cpp -- see coop/building/building_state.h.

#include "coop/building/building_state.h"

#include "coop/building/building_enrol.h"  // WireableKey
#include "coop/building/building_session.h"
#include "coop/building/laid_candle.h"
#include "coop/building/laid_faucet.h"
#include "coop/dev/building_state_drill.h"
#include "coop/element/registry.h"
#include "coop/items/save_record_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>

namespace coop::building_state {
namespace {

namespace W  = coop::save_record_wire;
namespace SR = ue_wrap::save_record;
namespace N  = coop::net;

// The walls, posters, rugs, the candle and the faucet, then the nails: the last seven names are kNailClasses.
constexpr const wchar_t* kFamily[] = {L"customWall_C",     L"customWall_unfinished_C", L"customWall_wetConcrete_C",
                                      L"customWall_rad_C", L"poster_C",                L"poster_c_C",
                                      L"poster_treehouse_C", kRugClasses[0],           kRugClasses[1],
                                      coop::laid_candle::kPieceClass, coop::laid_faucet::kPieceClass,
                                      kNailClasses[0],     kNailClasses[1],            kNailClasses[2],
                                      kNailClasses[3],     kNailClasses[4],            kNailClasses[5],
                                      kNailClasses[6]};
static_assert(sizeof(kFamily) / sizeof(kFamily[0]) == kFamilyCount, "kFamilyCount names the family's classes");
constexpr float kMaxScale = 100.f;  // a sanity bound on a record's scale components, no measurement behind it
constexpr size_t kKeyBytes = 31;    // a WireKey's data
constexpr size_t kClassBytes = 63;  // a WireClassName's data
constexpr size_t kRugTextMax = 255;  // a Windows file name's own limit, in UTF-16 units
constexpr float kCandleTimeMax = 86400.f;  // a sanity bound: a lit candle burns 1800 s, and `ignite` takes a flame's fuel
constexpr std::chrono::seconds kSweepEvery{1};
constexpr std::chrono::seconds kAssemblyTtl{10};

coop::blob_chunks::Assembler g_asm;
std::chrono::steady_clock::time_point g_nextSweep{};
ReceiveFn g_receiver = nullptr;
ReceiveFn g_markReceiver = nullptr;
unsigned long long g_refused = 0;

bool Finite(float f) { return std::isfinite(f); }

// ---- the wire's pieces ----

void PutWide(std::vector<uint8_t>& b, const std::wstring& s, size_t cap) {
    W::AppU8(b, static_cast<uint8_t>(s.size()));
    for (size_t i = 0; i < cap; ++i) W::AppU8(b, i < s.size() ? static_cast<uint8_t>(s[i] & 0xFF) : 0);
}

bool GetWide(const std::vector<uint8_t>& b, size_t& o, size_t cap, std::wstring& out) {
    uint8_t len = 0;
    if (!W::RdU8(b, o, len) || len > cap || o + cap > b.size()) return false;
    out.clear();
    for (size_t i = 0; i < len; ++i) out.push_back(static_cast<wchar_t>(b[o + i]));
    o += cap;
    return true;
}

bool PutKey(std::vector<uint8_t>& b, const std::wstring& key) {
    if (!coop::building_enrol::WireableKey(key)) return false;
    PutWide(b, key, kKeyBytes);
    return true;
}

bool PutClass(std::vector<uint8_t>& b, const std::wstring& cls) {
    if (!IsFamilyName(cls)) return false;
    PutWide(b, cls, kClassBytes);
    return true;
}

void Header(std::vector<uint8_t>& b, uint8_t op, uint32_t eid) {
    b.clear();
    W::AppU8(b, op);
    W::AppU32(b, eid);
}

// ---- the bounds ----

// The first bound missed: it names itself and the judge says false.
bool Bad(const char*& why, const char* msg) {
    why = msg;
    return false;
}

// An eid a nail's suffix may name: 0 (no element) or one in the host's range.
bool EidOrNone(uint32_t eid) { return eid == 0 || coop::element::Registry::IsAllowedHostAllocatedEid(eid); }

// A nail's record is exactly what its getData writes: names[0] the two end keys (each empty, "None" or a key a piece can
// carry: a pin to the world records an empty or None end), bools[0] {broken, static, nailed}, vectors[0] the two pin
// locations and rotators[0] the two pin rotations; no other group holds a row.
bool NailRecordInBounds(const SR::SaveRecord& r, const char*& why) {
    if (r.names.size() != 1 || r.names[0].size() != 2) return Bad(why, "a nail record whose names are not one group of two");
    for (const std::wstring& n : r.names[0])
        if (!NailEndKeyCarriable(n)) return Bad(why, "a nail end key that names nothing");
    if (r.bools.size() != 1 || r.bools[0].size() != 3) return Bad(why, "a nail record whose bools are not one group of three");
    for (uint8_t b : r.bools[0])
        if (b > 1) return Bad(why, "a nail flag that is not 0 or 1");
    if (r.vectors.size() != 1 || r.vectors[0].size() != 2) return Bad(why, "a nail record whose vectors are not one group of two");
    for (const auto& v : r.vectors[0])
        for (float f : v)
            if (!Finite(f) || std::fabs(f) > N::kMaxCoord) return Bad(why, "a nail pin location outside the world");
    if (r.rotators.size() != 1 || r.rotators[0].size() != 2) return Bad(why, "a nail record whose rotators are not one group of two");
    for (const auto& v : r.rotators[0])
        for (float f : v)
            if (!Finite(f)) return Bad(why, "a nail pin rotation that is not finite");
    if (!r.floats.empty() || !r.ints.empty() || !r.strings.empty() || !r.classes.empty() || !r.transforms.empty() ||
        !r.bytes.empty() || !r.nested.empty() || r.nestedCarried)
        return Bad(why, "a nail record with a group its getData never writes");
    return true;
}

// A rug's record is exactly what its getData writes: ints[0] {type, skin}, strings an empty group (its base writes none) and
// {name, the picture's file name}, and no other group. A name or a file name longer than a Windows file name, or with a
// control character, names nothing; any other text is taken, so a picture's name never keeps a rug from a client.
bool RugRecordInBounds(const SR::SaveRecord& r, const char*& why) {
    if (r.ints.size() != 1 || r.ints[0].size() != 2) return Bad(why, "a rug record whose ints are not one group of two");
    if (r.strings.size() != 2 || !r.strings[0].empty() || r.strings[1].size() != 2)
        return Bad(why, "a rug record whose strings are not an empty group and a group of two");
    for (const std::wstring& s : r.strings[1]) {
        if (s.size() > kRugTextMax) return Bad(why, "a rug name longer than a file name");
        for (wchar_t c : s)
            if (c < 0x20) return Bad(why, "a rug name with a control character");
    }
    if (!r.bools.empty() || !r.floats.empty() || !r.vectors.empty() || !r.rotators.empty() || !r.classes.empty() ||
        !r.transforms.empty() || !r.bytes.empty() || !r.names.empty() || !r.nested.empty() || r.nestedCarried)
        return Bad(why, "a rug record with a group its getData never writes");
    return true;
}

// A candle's record is exactly what its getData writes: floats {time}, ints {type}, names {attach_key}, and no other group.
// The time of a candle that is out is what its last tick left, a little below 0.
bool CandleRecordInBounds(const SR::SaveRecord& r, const char*& why) {
    if (r.floats.size() != 1 || r.floats[0].size() != 1 || std::fabs(r.floats[0][0]) > kCandleTimeMax)
        return Bad(why, "a candle record whose burn time is not one number a candle has");
    if (r.ints.size() != 1 || r.ints[0].size() != 1 || r.ints[0][0] < 0 || r.ints[0][0] >= coop::laid_candle::kModels)
        return Bad(why, "a candle record whose model is not one the game has");
    if (r.names.size() != 1 || r.names[0].size() != 1 || !NailEndKeyCarriable(r.names[0][0]))
        return Bad(why, "a candle record whose carrier is not one key");
    if (!r.bools.empty() || !r.strings.empty() || !r.vectors.empty() || !r.rotators.empty() || !r.classes.empty() ||
        !r.transforms.empty() || !r.bytes.empty() || !r.nested.empty() || r.nestedCarried)
        return Bad(why, "a candle record with a group its getData never writes");
    return true;
}

// A faucet's record is exactly what its getData writes: bools {its tap}, names {the key of the hose on it}, and no other group.
bool FaucetRecordInBounds(const SR::SaveRecord& r, const char*& why) {
    if (r.bools.size() != 1 || r.bools[0].size() != 1 || r.bools[0][0] > 1)
        return Bad(why, "a faucet record whose tap is not one flag");
    if (r.names.size() != 1 || r.names[0].size() != 1 || !NailEndKeyCarriable(r.names[0][0]))
        return Bad(why, "a faucet record whose hose is not one key");
    if (!r.floats.empty() || !r.ints.empty() || !r.strings.empty() || !r.vectors.empty() || !r.rotators.empty() ||
        !r.classes.empty() || !r.transforms.empty() || !r.bytes.empty() || !r.nested.empty() || r.nestedCarried)
        return Bad(why, "a faucet record with a group its getData never writes");
    return true;
}

bool InBounds(const SR::SaveRecord& r, const std::wstring& cls, const char*& why) {
    if (!IsFamilyName(r.className)) return Bad(why, "a record of a class outside the family");
    if (!cls.empty() && !SameClassName(r.className, cls.c_str())) return Bad(why, "a record whose class is not the op's");
    if (!coop::building_enrol::WireableKey(r.key)) return Bad(why, "a record whose key names no piece");
    // The transform: quaternion, location, scale.
    for (float f : r.xform)
        if (!Finite(f)) return Bad(why, "a record transform that is not finite");
    for (int i = 4; i < 7; ++i)
        if (std::fabs(r.xform[static_cast<size_t>(i)]) > N::kMaxCoord) return Bad(why, "a record location outside the world");
    for (int i = 7; i < 10; ++i) {
        const float s = r.xform[static_cast<size_t>(i)];
        if (!(s > 0.f) || s > kMaxScale) return Bad(why, "a record scale outside (0, 100]");
    }
    for (const auto& g : r.floats)
        for (float f : g)
            if (!Finite(f)) return Bad(why, "a record float that is not finite");
    if (IsHealthWallName(r.className) && !r.floats.empty() && !r.floats[0].empty() && r.floats[0][0] < 0.f)
        return Bad(why, "a wall record with negative health");
    if (!r.signals.empty()) return Bad(why, "a record with signal rows");
    if (IsRugName(r.className)) return RugRecordInBounds(r, why);
    if (IsCandleName(r.className)) return CandleRecordInBounds(r, why);
    if (IsFaucetName(r.className)) return FaucetRecordInBounds(r, why);
    return !IsNailName(r.className) || NailRecordInBounds(r, why);
}

void PutSuffix(std::vector<uint8_t>& b, const NailSuffix& s) {
    W::AppU32(b, s.eidA);
    W::AppU32(b, s.eidB);
    W::AppU32(b, s.parentEid);
    for (float f : s.relLoc) W::AppF32(b, f);
    for (float f : s.relRot) W::AppF32(b, f);
}

// A suffix off the wire, bounded: its element ids are none or the host's, its location is in the world, its numbers finite.
bool GetSuffix(const std::vector<uint8_t>& b, size_t& o, NailSuffix& s, const char*& why) {
    bool ok = W::RdU32(b, o, s.eidA) && W::RdU32(b, o, s.eidB) && W::RdU32(b, o, s.parentEid);
    for (float& f : s.relLoc) ok = ok && W::RdF32(b, o, f);
    for (float& f : s.relRot) ok = ok && W::RdF32(b, o, f);
    if (!ok) return Bad(why, "a nail suffix cut short");
    if (!EidOrNone(s.eidA) || !EidOrNone(s.eidB) || !EidOrNone(s.parentEid))
        return Bad(why, "a nail suffix element id outside the host's range");
    for (float f : s.relLoc)
        if (!Finite(f) || std::fabs(f) > N::kMaxCoord) return Bad(why, "a nail suffix location outside the world");
    for (float f : s.relRot)
        if (!Finite(f)) return Bad(why, "a nail suffix rotation that is not finite");
    return true;
}

bool GetPose(const std::vector<uint8_t>& b, size_t& o, float (&pose)[6]) {
    bool ok = true;
    for (float& f : pose) ok = ok && W::RdF32(b, o, f);
    if (!ok) return false;
    for (float f : pose)
        if (!Finite(f)) return false;
    return std::fabs(pose[0]) <= N::kMaxCoord && std::fabs(pose[1]) <= N::kMaxCoord && std::fabs(pose[2]) <= N::kMaxCoord;
}

bool ReadRecord(const std::vector<uint8_t>& b, size_t& o, SR::SaveRecord& r) { return W::DeSave(b, o, r); }

// The suffix behind a birth's or a state's record: a nail has one, any other class has none.
bool ReadSuffixFor(const std::vector<uint8_t>& b, size_t& o, Decoded& out, const char*& why) {
    out.hasSuffix = IsNailName(out.cls);
    if (out.hasSuffix) return GetSuffix(b, o, out.suffix, why);
    if (o != b.size()) return Bad(why, "bytes after a record that is no nail's: a suffix on a class that takes none");
    return true;
}

void Refuse(const char* why, uint8_t op) {
    ++g_refused;
    UE_LOGW("building_state: op %u dropped (%s)", static_cast<unsigned>(op), why);
}

}  // namespace

bool SameClassName(const std::wstring& a, const wchar_t* b) {
    if (coop::dev::building_state_drill::CurrentArm() == coop::dev::building_state_drill::Arm::PosterCaseOff) return a == b;
    const size_t n = std::wcslen(b);
    return a.size() == n && _wcsnicmp(a.c_str(), b, n) == 0;
}

bool IsFamilyName(const std::wstring& name) {
    for (const wchar_t* f : kFamily)
        if (SameClassName(name, f)) return true;
    return false;
}

const wchar_t* FamilyName(size_t index) { return index < kFamilyCount ? kFamily[index] : nullptr; }

bool IsRugName(const std::wstring& name) {
    for (const wchar_t* cls : kRugClasses)
        if (SameClassName(name, cls)) return true;
    return false;
}

bool IsCandleName(const std::wstring& name) { return SameClassName(name, coop::laid_candle::kPieceClass); }

bool IsFaucetName(const std::wstring& name) { return SameClassName(name, coop::laid_faucet::kPieceClass); }

bool IsNailName(const std::wstring& name) {
    for (const wchar_t* cls : kNailClasses)
        if (SameClassName(name, cls)) return true;
    return false;
}

bool NailEndKeyCarriable(const std::wstring& key) {
    return key.empty() || key == L"None" || coop::building_enrol::WireableKey(key);
}

bool NailBroken(const SR::SaveRecord& rec) { return !rec.bools.empty() && !rec.bools[0].empty() && rec.bools[0][0] != 0; }

bool IsHealthWallName(const std::wstring& name) {
    for (const wchar_t* cls : kHealthWallClasses)
        if (SameClassName(name, cls)) return true;
    return false;
}

bool EncodeBirth(uint32_t eid, bool damaged, const std::wstring& key, const std::wstring& cls, const SR::SaveRecord& rec,
                 const NailSuffix* suffix, std::vector<uint8_t>& out) {
    Header(out, N::kBuildingStateBirth, eid);
    W::AppU8(out, damaged ? 1 : 0);
    if (!PutKey(out, key) || !PutClass(out, cls) || IsNailName(cls) != (suffix != nullptr)) return false;
    W::SerSave(out, rec);
    if (suffix) PutSuffix(out, *suffix);
    return true;
}

bool EncodeState(uint32_t eid, bool damaged, const SR::SaveRecord& rec, const NailSuffix* suffix,
                 std::vector<uint8_t>& out) {
    if (!IsFamilyName(rec.className) || IsNailName(rec.className) != (suffix != nullptr)) return false;
    Header(out, N::kBuildingStateState, eid);
    W::AppU8(out, damaged ? 1 : 0);
    W::SerSave(out, rec);
    if (suffix) PutSuffix(out, *suffix);
    return true;
}

void EncodeDestroy(uint32_t eid, std::vector<uint8_t>& out) { Header(out, N::kBuildingStateDestroy, eid); }

bool EncodeMark(uint32_t eid, const Mark& m, std::vector<uint8_t>& out) {
    Header(out, N::kBuildingStateMark, eid);
    W::AppU8(out, m.step);
    W::AppU8(out, m.present ? 1 : 0);
    if (!PutKey(out, m.key)) return false;
    W::AppF32(out, m.health);
    W::AppF32(out, m.crack);
    for (float f : m.loc) W::AppF32(out, f);
    W::AppF32(out, m.yaw);
    for (float f : m.scale) W::AppF32(out, f);
    return true;
}

bool EncodeNailMark(const NailMark& m, std::vector<uint8_t>& out) {
    Header(out, N::kBuildingStateNailMark, m.nailEid);
    W::AppU8(out, m.step);
    W::AppU32(out, m.nailEid);
    PutSuffix(out, m.ends);
    W::AppU8(out, m.nailed);
    W::AppU8(out, m.broken);
    W::AppU32(out, m.dropEid);
    for (float f : m.poseA) W::AppF32(out, f);
    for (float f : m.poseB) W::AppF32(out, f);
    return true;
}

bool Decode(const std::vector<uint8_t>& b, Decoded& out, const char*& why) {
    out = Decoded{};
    size_t o = 0;
    uint8_t flag = 0;
    if (!W::RdU8(b, o, out.op) || !W::RdU32(b, o, out.eid)) return Bad(why, "a header cut short");
    if (out.op < N::kBuildingStateBirth || out.op > N::kBuildingStateNailMark) return Bad(why, "an op that is not one");
    const bool isMark = out.op == N::kBuildingStateMark || out.op == N::kBuildingStateNailMark;
    if (!coop::element::Registry::IsAllowedHostAllocatedEid(out.eid) && !isMark)
        return Bad(why, "an element id outside the host's range");
    switch (out.op) {
    case N::kBuildingStateBirth:
        if (!W::RdU8(b, o, flag) || flag > 1) return Bad(why, "a damage flag that is not 0 or 1");
        out.damaged = flag == 1;
        if (!GetWide(b, o, kKeyBytes, out.key) || !coop::building_enrol::WireableKey(out.key))
            return Bad(why, "a key that names no piece");
        if (!GetWide(b, o, kClassBytes, out.cls) || !IsFamilyName(out.cls)) return Bad(why, "a class outside the family");
        if (!ReadRecord(b, o, out.rec)) return Bad(why, "a record that does not decode");
        if (!InBounds(out.rec, out.cls, why)) return false;
        if (out.rec.key != out.key) return Bad(why, "a record whose key is not the op's");
        if (!ReadSuffixFor(b, o, out, why)) return false;
        break;
    case N::kBuildingStateState:
        if (!W::RdU8(b, o, flag) || flag > 1) return Bad(why, "a damage flag that is not 0 or 1");
        out.damaged = flag == 1;
        if (!ReadRecord(b, o, out.rec)) return Bad(why, "a record that does not decode");
        if (!InBounds(out.rec, std::wstring(), why)) return false;
        out.key = out.rec.key;
        out.cls = out.rec.className;
        if (!ReadSuffixFor(b, o, out, why)) return false;
        break;
    case N::kBuildingStateDestroy:
        break;
    case N::kBuildingStateMark: {
        uint8_t present = 0;
        Mark& m = out.mark;
        if (!W::RdU8(b, o, m.step) || !W::RdU8(b, o, present) || present > 1) return Bad(why, "a mark header cut short");
        m.present = present == 1;
        if (!GetWide(b, o, kKeyBytes, m.key) || !coop::building_enrol::WireableKey(m.key))
            return Bad(why, "a mark key that names no piece");
        bool ok = W::RdF32(b, o, m.health) && W::RdF32(b, o, m.crack);
        for (float& f : m.loc) ok = ok && W::RdF32(b, o, f);
        ok = ok && W::RdF32(b, o, m.yaw);
        for (float& f : m.scale) ok = ok && W::RdF32(b, o, f);
        if (!ok) return Bad(why, "a mark body cut short");
        for (float f : {m.health, m.crack, m.loc[0], m.loc[1], m.loc[2], m.yaw, m.scale[0], m.scale[1], m.scale[2]})
            if (!Finite(f)) return Bad(why, "a mark float that is not finite");
        break;
    }
    case N::kBuildingStateNailMark: {
        NailMark& m = out.nailMark;
        if (!W::RdU8(b, o, m.step) || !W::RdU32(b, o, m.nailEid)) return Bad(why, "a nail mark header cut short");
        if (!coop::element::Registry::IsAllowedHostAllocatedEid(m.nailEid)) return Bad(why, "a nail mark element id outside the host's range");
        if (!GetSuffix(b, o, m.ends, why)) return false;
        if (!W::RdU8(b, o, m.nailed) || !W::RdU8(b, o, m.broken) || !W::RdU32(b, o, m.dropEid))
            return Bad(why, "a nail mark body cut short");
        if (m.nailed > 1 || m.broken > 1) return Bad(why, "a nail mark flag that is not 0 or 1");
        if (!EidOrNone(m.dropEid)) return Bad(why, "a nail mark element id outside the host's range");
        if (!GetPose(b, o, m.poseA) || !GetPose(b, o, m.poseB)) return Bad(why, "a nail mark pose that is not finite or is outside the world");
        break;
    }
    }
    if (o != b.size()) return Bad(why, "bytes left over after the op");
    return true;
}

void SetReceiver(ReceiveFn fn) { g_receiver = fn; }
void SetMarkReceiver(ReceiveFn fn) { g_markReceiver = fn; }

void OnChunk(const N::BlobChunkPayload& chunk, int senderPeerSlot) {
    UE_ASSERT_GAME_THREAD("building_state::OnChunk");
    if (senderPeerSlot != 0 || !coop::building_session::ActiveSession(N::Role::Client)) {
        Refuse("not the host's word to a client", 0);
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (!g_asm.Idle() && now >= g_nextSweep) {  // a half-assembly whose rest never came is dropped here, not by a tick
        g_asm.Sweep(now, kAssemblyTtl);
        g_nextSweep = now + kSweepEvery;
    }
    std::vector<uint8_t> blob;
    if (!g_asm.OnChunk(chunk, static_cast<uint8_t>(senderPeerSlot), blob)) return;
    Decoded op;
    const char* why = "";
    if (!Decode(blob, op, why)) {
        Refuse(why, blob.empty() ? 0 : blob[0]);
        return;
    }
    if (op.op == N::kBuildingStateMark || op.op == N::kBuildingStateNailMark) {
        if (coop::dev::building_state_drill::CurrentArm() == coop::dev::building_state_drill::Arm::Off) {
            Refuse("a mark while the building state drill is off", op.op);
            return;
        }
        if (g_markReceiver) g_markReceiver(op);
        return;
    }
    if (g_receiver) g_receiver(op);
}

void Clear() { g_asm.Clear(); }

}  // namespace coop::building_state
