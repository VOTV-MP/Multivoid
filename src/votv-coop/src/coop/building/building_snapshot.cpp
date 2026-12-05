// coop/building/building_snapshot.cpp -- see coop/building/building_snapshot.h.

#include "coop/building/building_snapshot.h"

#include "coop/building/building_adopt.h"
#include "coop/building/building_birth.h"  // IsFamilyPiece, SendReplayState
#include "coop/building/building_laid.h"  // [dev] Silenced
#include "coop/building/building_enrol.h"  // WireableKey
#include "coop/building/building_lifecycle.h"
#include "coop/element/building.h"
#include "coop/element/element.h"  // kHostRangeSize
#include "coop/element/mirror_managers.h"  // BuildingMirrors
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/player/players_registry.h"  // kMaxPeers
#include "ue_wrap/actors/prop.h"           // IsClassBuildPiece
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"  // TryGetActorLocation

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::building_snapshot {
namespace {

namespace N  = coop::net;
namespace OI = ue_wrap::object_index;

// The client's tally of the replay in progress, said at its end op.
struct Tally {
    int pieces = 0;
    int gones = 0;
    int refused = 0;  // ops that failed a bound
    int ops = 0;      // piece and gone ops that arrived, whatever became of them
    bool capSaid = false;
};
Tally g_tally;

// A replay names a piece once per host element id and a lost copy once per piece it cut, so no honest replay carries more
// piece and gone ops than the host range holds ids; a count past that is refused, so a peer that sends without end cannot
// grow the lane's queues without bound.
constexpr int kMaxOpsPerReplay = static_cast<int>(coop::element::kHostRangeSize);

std::wstring Widen(const std::string& s) {
    std::wstring w;
    w.reserve(s.size());
    for (char c : s) w.push_back(static_cast<wchar_t>(static_cast<unsigned char>(c)));
    return w;
}

void FillClass(N::WireClassName& out, const std::string& cls) {
    out = N::WireClassName{};
    const size_t n = cls.size() < sizeof(out.data) ? cls.size() : sizeof(out.data);
    for (size_t i = 0; i < n; ++i) out.data[i] = cls[i];
    out.len = static_cast<uint8_t>(n);
}

// A WireKey the sender filled: its length within the field, and a key a piece can carry.
bool ReadKey(const N::WireKey& k, std::wstring& out) {
    if (k.len > sizeof(k.data)) return false;
    out = N::StringFromWireKey(k);
    return coop::building_enrol::WireableKey(out);
}

// The op's location: finite, and within the world's extent (net::kMaxCoord, as every world position on the wire).
bool ReadLocation(const N::BuildingSnapshotPayload& p, ue_wrap::FVector& out) {
    const float v[3] = {p.locX, p.locY, p.locZ};
    for (float f : v)
        if (!std::isfinite(f) || std::fabs(f) > N::kMaxCoord) return false;
    out = ue_wrap::FVector{p.locX, p.locY, p.locZ};
    return true;
}

bool ReadClass(const N::WireClassName& c, std::wstring& out) {
    if (c.len == 0 || c.len > sizeof(c.data)) return false;
    out.clear();
    for (size_t i = 0; i < c.len; ++i) {
        const unsigned char ch = static_cast<unsigned char>(c.data[i]);
        if (ch < 0x21 || ch > 0x7E) return false;
        out.push_back(static_cast<wchar_t>(ch));
    }
    return true;
}

bool Send(coop::net::Session& s, int slot, const N::BuildingSnapshotPayload& p) {
    return s.SendReliableToSlot(slot, N::ReliableKind::BuildingSnapshot, &p, sizeof(p));
}

void Refuse(const char* why, const N::BuildingSnapshotPayload& p) {
    ++g_tally.refused;
    UE_LOGW("building_snapshot: op %u dropped (%s)", static_cast<unsigned>(p.op), why);
}

}  // namespace

void SendPiecesToSlot(int slot) {
    if (slot < 1 || slot >= static_cast<int>(coop::players::kMaxPeers)) return;
    auto* s = coop::building_lifecycle::ActiveSession(N::Role::Host);
    if (!s) return;
    const auto began = std::chrono::steady_clock::now();
    std::vector<coop::element::Building*> rows;
    coop::element::BuildingMirrors().Snapshot(rows);
    int sent = 0, dead = 0, failed = 0, unplaced = 0, stateFailed = 0;
    for (coop::element::Building* row : rows) {
        void* const actor = row->LiveActor();
        if (!actor) {  // its actor is gone: the row is released at the death seam
            ++dead;
            continue;
        }
        N::BuildingSnapshotPayload p{};
        p.op = N::kBuildingSnapshotPiece;
        p.eid = static_cast<uint32_t>(row->GetId());
        ue_wrap::FVector at;  // the world origin when the read fails: counted, and the joiner then has only the key
        if (!ue_wrap::engine::TryGetActorLocation(actor, at)) ++unplaced;
        p.locX = at.X;
        p.locY = at.Y;
        p.locZ = at.Z;
        N::WireKeyFromString(Widen(row->GetName()), p.key);
        N::WireKeyFromString(Widen(row->OrigKey().empty() ? row->GetName() : row->OrigKey()), p.origKey);
        FillClass(p.cls, row->GetTypeName());
        if (coop::building_laid::Silenced(Widen(row->GetTypeName()))) continue;  // [dev] building_laid_family_off
        if (Send(*s, slot, p)) ++sent;
        else ++failed;
        // A piece's state follows its identity, before the end op: the joiner holds both when it settles.
        if (coop::building_birth::IsFamilyPiece(ue_wrap::reflection::ClassOf(actor)) &&
            !coop::building_birth::SendReplayState(*s, slot, actor, *row))
            ++stateFailed;
    }
    N::BuildingSnapshotPayload end{};
    end.op = N::kBuildingSnapshotEnd;
    const bool endSent = Send(*s, slot, end);
    // The pieces and their states go in one frame: the cost is said per join, before any budget is designed for it.
    const double elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    UE_LOGI("building_snapshot: slot %d is told %d piece(s) (%d with a dead actor left out, %d with no readable location, "
            "%d did not send, %d states did not send), then the end%s, in %.2f ms",
            slot, sent, dead, unplaced, failed, stateFailed, endSent ? "" : " -- the end did not send", elapsedMs);
}

bool SendGone(int slot, const std::wstring& key, const ue_wrap::FVector& at) {
    auto* s = coop::building_lifecycle::ActiveSession(N::Role::Host);
    if (!s || slot < 1 || slot >= static_cast<int>(coop::players::kMaxPeers)) return false;
    N::BuildingSnapshotPayload p{};
    p.op = N::kBuildingSnapshotGone;
    p.locX = at.X;
    p.locY = at.Y;
    p.locZ = at.Z;
    N::WireKeyFromString(key, p.key);
    return Send(*s, slot, p);
}

void OnMsg(const N::BuildingSnapshotPayload& p, int senderPeerSlot) {
    UE_ASSERT_GAME_THREAD("building_snapshot::OnMsg");
    if (senderPeerSlot != 0 || !coop::building_lifecycle::ActiveSession(N::Role::Client)) {
        Refuse("not the host's word to a client", p);
        return;
    }
    if ((p.op == N::kBuildingSnapshotPiece || p.op == N::kBuildingSnapshotGone) &&
        ++g_tally.ops > kMaxOpsPerReplay) {
        ++g_tally.refused;  // counted, and said once
        if (!g_tally.capSaid) {
            g_tally.capSaid = true;
            UE_LOGW("building_snapshot: past %d piece and gone ops in one replay -- the rest are dropped", kMaxOpsPerReplay);
        }
        return;
    }
    std::wstring key;
    ue_wrap::FVector at;
    switch (p.op) {
    case N::kBuildingSnapshotPiece: {
        std::wstring orig, cls;
        if (!coop::element::Registry::IsAllowedHostAllocatedEid(p.eid)) return Refuse("an element id outside the host's range", p);
        if (!ReadKey(p.key, key) || !ReadKey(p.origKey, orig)) return Refuse("a key that names no piece", p);
        if (!ReadClass(p.cls, cls)) return Refuse("a class name that is not one", p);
        if (!ReadLocation(p, at)) return Refuse("a location that is not finite or is outside the world", p);
        // The class resolves on the game thread: a subclass of a root is a piece by its chain, not its name.
        void* const klass = OI::ClassByName(cls.c_str());
        if (!klass || !ue_wrap::prop::IsClassBuildPiece(klass)) return Refuse("a class that is no building piece here", p);
        ++g_tally.pieces;
        coop::building_adopt::OnPiece(p.eid, key, orig, cls, at);
        return;
    }
    case N::kBuildingSnapshotGone:
        if (!ReadKey(p.key, key)) return Refuse("a key that names no piece", p);
        if (!ReadLocation(p, at)) return Refuse("a location that is not finite or is outside the world", p);
        ++g_tally.gones;
        coop::building_adopt::OnGone(key, at);
        return;
    case N::kBuildingSnapshotEnd:
        UE_LOGI("building_snapshot: the host's replay ended: %d piece(s), %d gone, %d dropped", g_tally.pieces,
                g_tally.gones, g_tally.refused);
        g_tally = Tally{};
        coop::building_adopt::OnEnd();
        return;
    default:
        return Refuse("an op that is not one", p);
    }
}

}  // namespace coop::building_snapshot
