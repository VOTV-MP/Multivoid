// coop/building/building_snapshot.cpp -- see coop/building/building_snapshot.h.

#include "coop/building/building_snapshot.h"

#include "coop/building/building_adopt.h"
#include "coop/building/building_enrol.h"  // WireableKey
#include "coop/building/building_lifecycle.h"
#include "coop/element/building.h"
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
};
Tally g_tally;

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
    std::vector<coop::element::Building*> rows;
    coop::element::BuildingMirrors().Snapshot(rows);
    int sent = 0, dead = 0, failed = 0;
    for (coop::element::Building* row : rows) {
        if (!row->LiveActor()) {  // its actor is gone: the row is released at the death seam
            ++dead;
            continue;
        }
        N::BuildingSnapshotPayload p{};
        p.op = N::kBuildingSnapshotPiece;
        p.eid = static_cast<uint32_t>(row->GetId());
        N::WireKeyFromString(Widen(row->GetName()), p.key);
        N::WireKeyFromString(Widen(row->OrigKey().empty() ? row->GetName() : row->OrigKey()), p.origKey);
        FillClass(p.cls, row->GetTypeName());
        if (Send(*s, slot, p)) ++sent;
        else ++failed;
    }
    N::BuildingSnapshotPayload end{};
    end.op = N::kBuildingSnapshotEnd;
    const bool endSent = Send(*s, slot, end);
    UE_LOGI("building_snapshot: slot %d is told %d piece(s) (%d with a dead actor left out, %d did not send), then the end%s",
            slot, sent, dead, failed, endSent ? "" : " -- the end did not send");
}

bool SendGone(int slot, const std::wstring& key) {
    auto* s = coop::building_lifecycle::ActiveSession(N::Role::Host);
    if (!s || slot < 1 || slot >= static_cast<int>(coop::players::kMaxPeers)) return false;
    N::BuildingSnapshotPayload p{};
    p.op = N::kBuildingSnapshotGone;
    N::WireKeyFromString(key, p.key);
    return Send(*s, slot, p);
}

void OnMsg(const N::BuildingSnapshotPayload& p, int senderPeerSlot) {
    UE_ASSERT_GAME_THREAD("building_snapshot::OnMsg");
    if (senderPeerSlot != 0 || !coop::building_lifecycle::ActiveSession(N::Role::Client)) {
        Refuse("not the host's word to a client", p);
        return;
    }
    std::wstring key;
    switch (p.op) {
    case N::kBuildingSnapshotPiece: {
        std::wstring orig, cls;
        if (!coop::element::Registry::IsAllowedHostAllocatedEid(p.eid)) return Refuse("an element id outside the host's range", p);
        if (!ReadKey(p.key, key) || !ReadKey(p.origKey, orig)) return Refuse("a key that names no piece", p);
        if (!ReadClass(p.cls, cls)) return Refuse("a class name that is not one", p);
        // The class resolves on the game thread: a subclass of a root is a piece by its chain, not its name.
        void* const klass = OI::ClassByName(cls.c_str());
        if (!klass || !ue_wrap::prop::IsClassBuildPiece(klass)) return Refuse("a class that is no building piece here", p);
        ++g_tally.pieces;
        coop::building_adopt::OnPiece(p.eid, key, orig, cls);
        return;
    }
    case N::kBuildingSnapshotGone:
        if (!ReadKey(p.key, key)) return Refuse("a key that names no piece", p);
        ++g_tally.gones;
        coop::building_adopt::OnGone(key);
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
