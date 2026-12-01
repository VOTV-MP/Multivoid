// coop/dev/drive_deny_drill.cpp -- see coop/dev/drive_deny_drill.h.

#include "coop/dev/drive_deny_drill.h"

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/dev/drill_props.h"
#include "coop/element/registry.h"
#include "coop/interactables/drive_payload_sync.h"
#include "coop/interactables/drive_rack_sync.h"
#include "coop/interactables/signal_wire.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/drive_chain.h"
#include "ue_wrap/engine/engine.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace coop::dev::drive_deny_drill {
namespace {

namespace R   = ue_wrap::reflection;
namespace E   = ue_wrap::engine;
namespace DC  = ue_wrap::drive_chain;
namespace EL  = coop::element;
namespace PS  = harness::autotest::peer_signal;
namespace RV  = coop::rig_verdict;
namespace DPR = coop::dev::drill_props;
namespace DRS = coop::drive_rack_sync;
namespace DP  = coop::drive_payload_sync;

constexpr const char* kTag = "drive-deny";
constexpr int kStepSec = 120;                    // a bound on the other peer's step or a copy's arrival: INVALID only
constexpr uint8_t kClientSlot = 1;               // the client whose take is sent as the loser's
constexpr uint32_t kForgedBlobSeq = 0x0DE70001u; // far from the client's own blob sequence numbers
constexpr const wchar_t* kRackCls = L"prop_driveRack_C";

template <class Fn>
void OnGT(Fn&& fn) {
    if (ue_wrap::game_thread::RunAndWait([&fn](std::atomic<int>& d) { fn(); d.store(1); }) != 1)
        UE_LOGE("drive-deny: a game-thread task faulted -- what it was to read stays unread");
}

// Poll `pred` on the game thread every 100 ms for at most `seconds`; a bound passing is an INVALID verdict (named).
template <class Pred>
bool WaitGT(const char* what, int seconds, Pred pred) {
    return PS::WaitFor(what, seconds, [&] {
        bool ok = false;
        OnGT([&] { ok = pred(); });
        return ok;
    });
}

// HOST: its player stands and its world has settled, so what the drill spawns is not taken back.
bool HostWorldUp() {
    return WaitGT("the host's world settled and the object index caught up", 360, [] {
        return coop::players::Registry::Get().Local() && coop::host_world_settle::Settled() &&
               ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
    });
}

// CLIENT: its join is over and the host's puppet stands here.
bool ClientJoined() {
    return WaitGT("this client's join complete", 480, [] {
        coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
        return harness::session_runtime::Session().connected() && coop::net_pump::HasAnnouncedWorldReady() &&
               coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle && host && host->valid();
    });
}

// The one row of the rack and of the drive a take from it gives: fixed content, a non-zero date (no receiver stamps one).
ue_wrap::signal_dynamic::Row TakenRow() {
    ue_wrap::signal_dynamic::Row r;
    r.name = L"DRIVE-DENY-0";
    r.id = L"DD-0";
    r.object = L"drivedeny";
    r.signal = L"drivedeny";
    r.size = 10.f;
    r.decoded = 10.f;
    r.date = 638000000000000000LL;
    r.frequency = 0;
    r.quality = 3;
    return r;
}

uint64_t HashOf(const ue_wrap::signal_dynamic::Row& row) {
    return coop::blob_chunks::Fnv64(coop::signal_wire::Serialize(row));
}

// Every member of a row, as a log's text: what two peers' readings of one drive are compared by.
std::string Describe(const ue_wrap::signal_dynamic::Row& r) {
    char b[512];
    std::snprintf(b, sizeof b,
                  "{name='%ls' id='%ls' object='%ls' signal='%ls' level=%d polarity=%d size=%g decoded=%g dlQuality=%g loc=(%g,%g) "
                  "date=%lld isCopy=%d freq=%u quality=%u objType=%u hasData=%d}",
                  r.name.c_str(), r.id.c_str(), r.object.c_str(), r.signal.c_str(), r.level, r.polarity, r.size, r.decoded,
                  r.downloadedAtQuality, r.locX, r.locY, static_cast<long long>(r.date), r.isCopy ? 1 : 0, r.frequency, r.quality,
                  r.objectType, r.hasData ? 1 : 0);
    return b;
}

// The live drive of the registry whose row carries the drill's name, or null (either peer).
void* DriveOfTheTake() {
    std::vector<EL::Registry::ActorIdPair> pairs;
    EL::Registry::Get().SnapshotActorsByType(EL::ElementType::Prop, pairs);
    for (const auto& p : pairs) {
        if (!p.actor || !R::IsLiveByIndex(p.actor, p.internalIdx) || !DC::IsDriveClass(R::ClassOf(p.actor))) continue;
        ue_wrap::signal_dynamic::Row row;
        if (DC::ReadDriveRow(p.actor, row) && row.name == TakenRow().name) return p.actor;
    }
    return nullptr;
}

// ---- the host ----

void RunHost() {
    if (!HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", kStepSec,
                [] { return harness::session_runtime::Session().IsSlotWorldReady(kClientSlot); }))
        return;

    // An empty rack dropped ahead of the host; the rack lane has met it when its eid is known. The take's row goes into its
    // slot 0 once the client's drive's row has been read as the host's copy holds it, so the slot carries what the drive does.
    ue_wrap::CachedObjRef rack;
    bool spawned = false;
    OnGT([&] {
        void* const me = coop::players::Registry::Get().Local();
        void* const cls = ue_wrap::item_spawn::LoadedClass(kRackCls);
        ue_wrap::FVector at{};
        if (!me || !cls || !DC::EnsureResolved() || !E::TryGetActorLocation(me, at)) return;
        const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
        void* made = nullptr;
        if (DPR::DropOnFloor(me, cls, nullptr, at.X + fwd.X * 250.f, at.Y + fwd.Y * 250.f, at.Z, 400.f, 50.f, 60.f, &made) !=
                DPR::Drop::Spawned || !made)
            return;
        rack.Set(made);
        spawned = true;
    });
    if (!spawned) {
        RV::Say(kTag, RV::Outcome::Invalid, "the host could not drop a drive rack");
        return;
    }
    uint32_t eid = 0;
    if (!WaitGT("the dropped rack enrolled and met by the rack lane", kStepSec, [&] {
            const EL::ElementId e = EL::Registry::Get().EidForActor(rack.Get());
            eid = e == EL::kInvalidId ? 0u : static_cast<uint32_t>(e);
            return eid != 0 && DRS::HostSeesRack(eid);
        }))
        return;
    uint64_t acceptedBefore = 0;
    OnGT([&] { acceptedBefore = DP::LaneCounts().accepted; });
    UE_LOGI("drive-deny: HOST rack eid %u met by the rack lane", eid);
    PS::Mark("rack", std::to_string(eid));

    // The client's drive, born carrying the row: its row reaches the host and is taken, and the host's copy stands.
    void* drive = nullptr;
    if (!WaitGT("the client's drive's row taken by the host", kStepSec, [&] {
            drive = DriveOfTheTake();
            return drive && DP::LaneCounts().accepted > acceptedBefore;
        }))
        return;
    // The row the client's drive carried as it sent it, and the one the host's copy holds after taking it: the hash of the
    // take is the first, the ring's is the rack slot's, so the slot is given the host copy's and the two must be one.
    std::string sentText;
    if (!PS::AwaitText("row_hash", sentText, kStepSec)) return;
    ue_wrap::CachedObjRef copy;
    ue_wrap::signal_dynamic::Row held;
    bool premise = false;
    OnGT([&] {
        copy.Set(drive);
        premise = DC::ReadDriveRow(drive, held) && std::to_string(HashOf(held)) == sentText;
    });
    if (!premise) {
        PS::Mark("judged", "I");
        UE_LOGW("drive-deny: HOST its copy reads %s (hash %llu); the client's drive sent hash %s", Describe(held).c_str(),
                static_cast<unsigned long long>(HashOf(held)), sentText.c_str());
        RV::Say(kTag, RV::Outcome::Invalid, "the host's copy of the drive reads another row than the client's drive sent (both fields are in the drill's lines)");
        return;
    }
    // The slot given the row, then emptied as the take that won: the rack lane sees each at its sweep and notes, at the
    // second, the hash of the row removed.
    uint64_t canonBefore = 0;
    OnGT([&] {
        canonBefore = DRS::HostCanonicalsSent();
        DC::RackRow in;
        in.has = true;
        in.row = held;
        DC::WriteRackRow(rack.Get(), 0, in);
        DC::CallRackGen(rack.Get());
    });
    if (!WaitGT("the rack lane's canonical of the filled rack", kStepSec, [&] { return DRS::HostCanonicalsSent() > canonBefore; }))
        return;
    OnGT([&] {
        canonBefore = DRS::HostCanonicalsSent();
        DC::WriteRackRow(rack.Get(), 0, DC::RackRow{});
        DC::CallRackGen(rack.Get());
    });
    if (!WaitGT("the rack lane's canonical of the emptied rack", kStepSec, [&] { return DRS::HostCanonicalsSent() > canonBefore; }))
        return;

    // The loser's take of slot 0, as the client's rack sweep would send it, after its drive's row. It enters the rack lane
    // where a chunk from the wire does, so the lane runs its own deny.
    bool standing = false;
    bool denied = false;
    OnGT([&] {
        const uint64_t deniesBefore = DRS::HostDeniesRun();
        coop::net::RackStateHead head{};
        head.rackEid = eid;
        head.op = 1;
        head.idx = 0;
        coop::net::BlobChunkPayload chunk{};
        chunk.blobSeq = kForgedBlobSeq;
        chunk.chunkIdx = 0;
        chunk.chunks = 1;
        chunk.chunkLen = static_cast<uint16_t>(sizeof(head));
        std::memcpy(chunk.data, &head, sizeof(head));
        DRS::OnRackStateChunk(chunk, kClientSlot);
        denied = DRS::HostDeniesRun() > deniesBefore;
        standing = R::IsLive(copy.Get());
    });
    if (!denied) {
        PS::Mark("judged", "I");
        RV::Say(kTag, RV::Outcome::Invalid, "the rack lane ran no deny for the loser's take (the chunk was dropped before its deny), so the reap was not asked");
        return;
    }
    UE_LOGI("drive-deny: HOST the take of slot 0 denied; the loser's drive %s", standing ? "STANDS" : "is destroyed");
    if (standing) {
        PS::Mark("judged", "F");
        RV::Say(kTag, RV::Outcome::Fail, "a rack take denied after its drive's row came left the drive standing on the host");
        return;
    }
    PS::Mark("judged", "P");
    std::string done;
    if (!PS::AwaitText("client_done", done, kStepSec) || done[0] != 'P') return;
    RV::Say(kTag, RV::Outcome::Pass, "a rack take denied after its drive's row came destroyed the drive on the host and on the client");
}

// ---- the client ----

void RunClient() {
    if (!ClientJoined()) return;
    PS::Mark("client_ready");
    std::string text;
    if (!PS::AwaitText("rack", text, kStepSec)) return;
    const uint32_t eid = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    if (eid == 0) {
        RV::Say(kTag, RV::Outcome::Invalid, "the host's rack text '%s' names no rack", text.c_str());
        return;
    }

    // What a take from the rack gives: a drive carrying the row, at the player. It goes to the host as a fresh birth and its
    // row follows. The row is read back after the game's own upd, as the lane reads it to send, and its hash left for the host.
    ue_wrap::CachedObjRef mine;
    ue_wrap::signal_dynamic::Row carried;
    bool made = false;
    OnGT([&] {
        void* const me = coop::players::Registry::Get().Local();
        ue_wrap::FVector at{};
        if (!me || !DC::EnsureResolved() || !DC::DriveClass() || !E::TryGetActorLocation(me, at)) return;
        void* const d = E::SpawnActor(DC::DriveClass(), {at.X, at.Y, at.Z + 90.f});
        if (!d || !DC::WriteDriveRow(d, TakenRow())) return;
        DC::CallDriveUpd(d);
        if (!DC::ReadDriveRow(d, carried)) return;
        mine.Set(d);
        made = true;
    });
    if (!made) {
        PS::Mark("judged", "I");
        RV::Say(kTag, RV::Outcome::Invalid, "this client could not spawn a drive carrying the row and read it back");
        return;
    }
    UE_LOGI("drive-deny: CLIENT a drive carrying %s spawned (hash %llu); its row goes to the host", Describe(carried).c_str(),
            static_cast<unsigned long long>(HashOf(carried)));
    PS::Mark("row_hash", std::to_string(HashOf(carried)));

    // The host's reading of its copy at the deny is the verdict; a FAIL or an INVALID there is said by the host.
    std::string judged;
    if (!PS::AwaitText("judged", judged, kStepSec) || judged[0] != 'P') return;
    // The host's destroy is relayed to every peer: this client's drive goes.
    if (!WaitGT("this client's own drive destroyed by the host's destroy", kStepSec, [&] { return !R::IsLive(mine.Get()); }))
        return;
    UE_LOGI("drive-deny: CLIENT its drive is gone");
    PS::Mark("client_done", "P");
}

}  // namespace

DWORD WINAPI Thread(LPVOID /*arg*/) {
    if (!PS::Begin(kTag)) return 0;
    if (harness::autotest::IsClientRole()) RunClient();
    else RunHost();
    return 0;
}

}  // namespace coop::dev::drive_deny_drill
