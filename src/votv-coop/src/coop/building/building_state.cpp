// coop/building/building_state.cpp -- see coop/building/building_state.h.

#include "coop/building/building_state.h"

#include "coop/building/building_enrol.h"  // WireableKey
#include "coop/building/building_lifecycle.h"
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

namespace coop::building_state {
namespace {

namespace W  = coop::save_record_wire;
namespace SR = ue_wrap::save_record;
namespace N  = coop::net;

constexpr const wchar_t* kFamily[] = {L"customWall_C",     L"customWall_unfinished_C", L"customWall_wetConcrete_C",
                                      L"customWall_rad_C", L"poster_C",                L"poster_c_C",
                                      L"poster_treehouse_C"};
static_assert(sizeof(kFamily) / sizeof(kFamily[0]) == kFamilyCount, "kFamilyCount names the family's classes");
constexpr float kMaxScale = 100.f;  // a sanity bound on a record's scale components, no measurement behind it
constexpr size_t kKeyBytes = 31;    // a WireKey's data
constexpr size_t kClassBytes = 63;  // a WireClassName's data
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

bool InBounds(const SR::SaveRecord& r, const std::wstring& cls, const char*& why) {
    if (!IsFamilyName(r.className)) return Bad(why, "a record of a class outside the family");
    if (!cls.empty() && r.className != cls) return Bad(why, "a record whose class is not the op's");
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
    return true;
}

bool ReadRecord(const std::vector<uint8_t>& b, size_t& o, SR::SaveRecord& r) { return W::DeSave(b, o, r); }

void Refuse(const char* why, uint8_t op) {
    ++g_refused;
    UE_LOGW("building_state: op %u dropped (%s)", static_cast<unsigned>(op), why);
}

}  // namespace

bool IsFamilyName(const std::wstring& name) {
    for (const wchar_t* f : kFamily)
        if (name == f) return true;
    return false;
}

const wchar_t* FamilyName(size_t index) { return index < kFamilyCount ? kFamily[index] : nullptr; }

bool IsHealthWallName(const std::wstring& name) {
    return name == L"customWall_C" || name == L"customWall_wetConcrete_C" || name == L"customWall_rad_C";
}

bool EncodeBirth(uint32_t eid, bool damaged, const std::wstring& key, const std::wstring& cls, const SR::SaveRecord& rec,
                 std::vector<uint8_t>& out) {
    Header(out, N::kBuildingStateBirth, eid);
    W::AppU8(out, damaged ? 1 : 0);
    if (!PutKey(out, key) || !PutClass(out, cls)) return false;
    W::SerSave(out, rec);
    return true;
}

bool EncodeState(uint32_t eid, bool damaged, const SR::SaveRecord& rec, std::vector<uint8_t>& out) {
    if (!IsFamilyName(rec.className)) return false;
    Header(out, N::kBuildingStateState, eid);
    W::AppU8(out, damaged ? 1 : 0);
    W::SerSave(out, rec);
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

bool Decode(const std::vector<uint8_t>& b, Decoded& out, const char*& why) {
    out = Decoded{};
    size_t o = 0;
    uint8_t flag = 0;
    if (!W::RdU8(b, o, out.op) || !W::RdU32(b, o, out.eid)) return Bad(why, "a header cut short");
    if (out.op < N::kBuildingStateBirth || out.op > N::kBuildingStateMark) return Bad(why, "an op that is not one");
    if (!coop::element::Registry::IsAllowedHostAllocatedEid(out.eid) && out.op != N::kBuildingStateMark)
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
        break;
    case N::kBuildingStateState:
        if (!W::RdU8(b, o, flag) || flag > 1) return Bad(why, "a damage flag that is not 0 or 1");
        out.damaged = flag == 1;
        if (!ReadRecord(b, o, out.rec)) return Bad(why, "a record that does not decode");
        if (!InBounds(out.rec, std::wstring(), why)) return false;
        out.key = out.rec.key;
        out.cls = out.rec.className;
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
    }
    if (o != b.size()) return Bad(why, "bytes left over after the op");
    return true;
}

void SetReceiver(ReceiveFn fn) { g_receiver = fn; }
void SetMarkReceiver(ReceiveFn fn) { g_markReceiver = fn; }

void OnChunk(const N::BlobChunkPayload& chunk, int senderPeerSlot) {
    UE_ASSERT_GAME_THREAD("building_state::OnChunk");
    if (senderPeerSlot != 0 || !coop::building_lifecycle::ActiveSession(N::Role::Client)) {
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
    if (op.op == N::kBuildingStateMark) {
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
