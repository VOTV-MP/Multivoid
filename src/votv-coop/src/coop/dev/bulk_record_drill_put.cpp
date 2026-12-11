// coop/dev/bulk_record_drill_put.cpp -- the bulk record drill's bigput arm (see coop/dev/bulk_record_drill.h). The host fills a
// basket past the blob ceiling; a client puts one more drive into it by the game's own put (the verbs the container intent drill's
// putrecord arm drives: the pocket, openPropInv, the screen's em_take with the own drive selected). The host says the verdict at
// its judgment of that put: PASS is the put's effect (the host's insert, the basket one record more), NoSpace for the byte cap is
// FAIL (the red: put_chunk_ceiling).

#include "bulk_record_drill_detail.h"
#include "container_route_drill_detail.h"
#include "drive_drill_verbs.h"  // Pocket: the player's own verb (co-located private header)

#include "harness/session_runtime.h"

#include "coop/dev/container_pick.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_props.h"
#include "coop/element/registry.h"
#include "coop/net/blob_chunks.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/container_act_host.h"
#include "coop/props/container_contents_sync.h"
#include "coop/props/container_record_edit.h"
#include "coop/props/container_slice_wire.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/record_feeder.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/desk/drive_chain.h"
#include "ue_wrap/actors/container_view.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::bulk_record_drill::detail {

namespace {

namespace R   = ue_wrap::reflection;
namespace E   = ue_wrap::engine;
namespace CV  = ue_wrap::container_view;
namespace EL  = coop::element;
namespace PS  = harness::autotest::peer_signal;
namespace RV  = coop::rig_verdict;
namespace RD  = coop::dev::container_route_drill::detail;
namespace DV  = coop::dev::drive_drill_verbs;
namespace DR  = coop::director;
namespace CP  = coop::dev::container_pick;
namespace DPR = coop::dev::drill_props;
namespace CC  = coop::props::container_contents_sync;
namespace RF  = coop::props::record_feeder;
namespace AH  = coop::props::container_act_host;
namespace CRE = coop::props::container_record_edit;
namespace CSW = coop::props::container_slice_wire;

constexpr float kItemFromBasketCm = 120.f;   // the drive the client takes, this far from the basket toward the host
constexpr int kWalkDeadlineS = 150;
constexpr int kStepBoundS = 20;              // the pocket's grant, the screen opening: INVALID only

// The drive the host spawns for the client to take and put.
ue_wrap::CachedObjRef g_item;

// HOST: the client's put was granted (set at the judgment), the basket's records and slice bytes then, and the put's slot.
std::atomic<bool> g_granted{false};
std::atomic<uint32_t> g_before{0};
std::atomic<size_t> g_bytes{0};
std::atomic<uint8_t> g_slot{0};

// HOST, on the game thread at the judgment of a client's put into the basket: the basket's slice, as the host's publish packs
// it, must be past the chunk ceiling and within the stream cap, else the fixture is not what the verdict is about (INVALID).
// A refusal for the byte cap is the verdict there (FAIL); a grant is only noted, and RunPutHost says PASS at the put's effect.
void OnDecision(const AH::dev::PutDecision& d) {
    if (d.slot == 0 || d.eid != g_eid.load()) return;
    uint64_t hash = 0;
    uint32_t n = 0;
    CC::ContentHashOf(d.eid, hash, n);
    std::vector<ue_wrap::save_record::SaveRecord> recs;
    const bool read = CRE::ReadRecords(d.eid, recs, /*neuterNested=*/true) == CRE::EditResult::Done;
    const size_t bytes = read ? CSW::SliceBytes(recs) : 0;
    if (!read || bytes <= coop::blob_chunks::MaxBlobBytes() || bytes > RF::kMaxRawBytes) {
        PS::Mark("judged");
        Say(RV::Outcome::Invalid, "the basket's slice is %zu B (%s): not past the %zu B chunk ceiling and within the %u B a stream "
            "carries", bytes, read ? "read" : "unreadable", coop::blob_chunks::MaxBlobBytes(), RF::kMaxRawBytes);
        return;
    }
    if (d.verdict == AH::internal::Verdict::Grant) {
        g_before.store(n);
        g_bytes.store(bytes);
        g_slot.store(d.slot);
        g_granted.store(true);
        return;
    }
    PS::Mark("judged");
    if (d.verdict == AH::internal::Verdict::NoSpace && d.bytesOver && !d.countAtCap) {
        Say(RV::Outcome::Fail, "the host refused a client's put as NoSpace (byte cap): the basket's %u record(s), %zu B, pass the %zu B "
            "chunk ceiling and are within the %u B a stream carries", n, bytes, coop::blob_chunks::MaxBlobBytes(), RF::kMaxRawBytes);
        return;
    }
    Say(RV::Outcome::Invalid, "the host judged the client's put %s%s, not a grant or a byte-cap refusal",
        AH::internal::VerdictName(d.verdict), d.countAtCap ? " (record cap)" : "");
}

// CLIENT: an INVALID, said here and told to the host so it ends too.
void ClientInvalid(const char* why) {
    Say(RV::Outcome::Invalid, "%s", why);
    PS::Mark("putinvalid");
}

bool PutEnded() {
    std::string t;
    return g_said.load() || PS::Peek("judged", t) || PS::Peek("putinvalid", t);
}

// HOST: the drive the client takes, dropped on the floor between the basket and the host, enrolled; its eid is told.
bool SpawnItem() {
    bool ok = false;
    int noFloor = 0, failed = 0;
    bool noClass = false;
    float hostZ = 0.f, basketZ = 0.f;
    OnGT([&] {
        void* const me = coop::players::Registry::Get().Local();
        // The class the basket's photo drives spawn by, loaded here when nothing in this world has loaded it yet.
        void* cls = ue_wrap::drive_chain::DriveClass();
        if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/prop_drive.prop_drive_C");
        ue_wrap::FVector host{}, basket{};
        noClass = !cls;
        if (!me || !cls || !E::TryGetActorLocation(me, host) || !E::TryGetActorLocation(g_actor.Get(), basket)) return;
        // Toward the host first (the client stands on that side), then the seven other directions around the basket: a fresh
        // game puts the host somewhere new each run, and one fixed spot can fall on a ledge or a prop.
        hostZ = host.Z;
        basketZ = basket.Z;
        // The floor search starts above both the host and the basket: the basket may still be settling, or lie lower than the
        // floor around it, and a search from its own height then finds no floor.
        const float fromZ = (host.Z > basket.Z ? host.Z : basket.Z) + 150.f;
        const float a0 = std::atan2(host.Y - basket.Y, host.X - basket.X);
        for (int k = 0; k < 8 && !ok; ++k) {
            const float a = a0 + static_cast<float>(k) * 0.785398f;
            void* item = nullptr;
            const DPR::Drop d = DPR::DropOnFloor(me, cls, nullptr, basket.X + std::cos(a) * kItemFromBasketCm,
                                                 basket.Y + std::sin(a) * kItemFromBasketCm, fromZ, 700.f, 50.f, 60.f, &item);
            if (d == DPR::Drop::Spawned && item) { ok = true; g_item.Set(item); }
            else if (d == DPR::Drop::NoFloor) ++noFloor;
            else ++failed;
        }
    });
    if (!ok) {
        if (noClass) { Say(RV::Outcome::Invalid, "the host could not drop the drive the client puts: prop_drive_C is not loaded"); return false; }
        Say(RV::Outcome::Invalid, "the host could not drop the drive the client puts: 8 spots around the basket, %d with no floor, "
            "%d failed to spawn (host z %.0f, basket z %.0f)", noFloor, failed, hostZ, basketZ);
        return false;
    }
    uint32_t eid = 0;
    if (!WaitGT("the drive enrolled", 60, [&] {
            const EL::ElementId e = EL::Registry::Get().EidForActor(g_item.Get());
            eid = e == EL::kInvalidId ? 0u : static_cast<uint32_t>(e);
            return eid != 0;
        }))
        return false;
    PS::Mark("item", std::to_string(eid));
    return true;
}

// CLIENT: the mirror of the host's actor `eid`, live; true once it is.
bool MirrorOf(uint32_t eid, void** out) {
    return WaitGT("this client's copy of the host's actor", kStepSec, [&] {
        void* const copy = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
        *out = copy && R::IsLive(copy) ? copy : nullptr;
        return *out != nullptr;
    });
}

// CLIENT: the walk to `to` with the director on its own thread; true on arrival.
bool WalkTo(const ue_wrap::FVector& to) {
    std::shared_ptr<DR::BackgroundWalk> walk;
    OnGT([&] { walk = DR::StartBackgroundWalk(to, CP::kStandCm, kWalkDeadlineS, /*carry=*/false); });
    if (!walk) return false;
    PS::WaitFor("this client's walk to the basket", kWalkDeadlineS + 30, [&] { return walk->state.load() != 0; }, /*abortOnTimeout=*/false);
    if (walk->state.load() == 1) return true;
    DR::CancelBackgroundWalk(*walk);
    return false;
}

// CLIENT, on the game thread: the own inventory's last drive selected on the open screen with the hover cleared, as the hotbar
// key's put reads it, and the screen's em_take pressed. `why` is filled when it could not.
bool SelectAndPut(void* basket, std::string& why) {
    void* const ui = RD::Screen();
    if (!ui || CV::Viewed() != basket) { why = "the inventory screen does not show the basket"; return false; }
    if (!RD::ClearHover(ui)) { why = "the screen's hovered container slot would not clear"; return false; }
    ue_wrap::inventory::LivePersonalStore store;
    int32_t sel = -1;
    if (ue_wrap::inventory::ReadLivePersonalStore(store))
        for (size_t i = store.records.size(); i-- > 0 && sel < 0;)
            if (store.records[i].className == RD::kDriveClass) sel = static_cast<int32_t>(i);
    const int32_t off = R::FindPropertyOffset(R::ClassOf(ui), L"selected");
    if (sel < 0 || off < 0) { why = "the own inventory holds no drive to select, or the screen has no selection"; return false; }
    std::memcpy(static_cast<uint8_t*>(ui) + off, &sel, sizeof(sel));
    RD::CallNoArg(ui, L"updSelect");
    CV::PutState st{};
    const char* failed = "";
    if (!CV::ReadPutState(ui, st, &failed) || st.hovered || !st.takeEnabled || st.index != sel) {
        why = std::string("the screen does not read as a put of the drive (") + failed + ")";
        return false;
    }
    if (!CV::RunPut(ui)) { why = "em_take did not dispatch"; return false; }
    return true;
}

}  // namespace

void RunPutHost() {
    if (!HostWorldUp()) return;
    OnGT([] {
        AH::dev::CountPutJudgements(true);   // the ring the put's inserted commit is read from
        AH::dev::SetPutDecisionObserver(&OnDecision);
    });
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", kStepSec, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return;
    if (!PlaceBasket() || !SpawnItem()) return;
    if (!PS::Await("client_has", kStepSec)) return;
    if (!FillBasket(/*markFinal=*/true)) return;
    if (!PS::WaitFor("the host's judgment of the client's put", 300, [] { return g_said.load() || g_granted.load(); })) return;
    if (!g_granted.load()) return;
    // A grant opens a reservation: the verdict is the put's effect, the host's own insert and the basket's count one more.
    const uint32_t eid = g_eid.load();
    const uint8_t slot = g_slot.load();
    uint32_t after = 0;
    if (!WaitGT("the host's insert of the client's put", 120, [&] {
            uint64_t hash = 0;
            return AH::dev::OrderSeq(eid, slot, /*grant=*/false) != 0 && CC::ContentHashOf(eid, hash, after) &&
                   after == g_before.load() + 1;
        }))
        return;
    PS::Mark("judged");
    Say(RV::Outcome::Pass, "the host granted a client's put and inserted it: the basket went from %u to %u record(s), its slice %zu B "
        "past the %zu B chunk ceiling and within the %u B a stream carries", g_before.load(), after, g_bytes.load(),
        coop::blob_chunks::MaxBlobBytes(), RF::kMaxRawBytes);
}

void RunPutClient() {
    if (!ClientJoined()) return;
    PS::Mark("client_ready");
    std::string text;
    if (!PS::AwaitText("container", text, kStepSec)) return;
    const uint32_t eid = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    g_eid.store(eid);
    void* basket = nullptr;
    if (!MirrorOf(eid, &basket)) return;
    PS::Mark("client_has");
    if (!PS::AwaitText("item", text, kStepSec)) return;
    void* item = nullptr;
    if (!MirrorOf(static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10)), &item)) return;
    // The host's fill and its small publish have landed here: the basket holds the contents the host judges the put against.
    if (!PS::WaitFor("the host's final contents in this client's basket", 240, [&] {
            uint64_t fin = 0, cur = 0;
            uint32_t finN = 0, n = 0;
            bool match = false;
            OnGT([&] { match = Final(fin, finN) && CC::ContentHashOf(eid, cur, n) && cur == fin; });
            return match;
        }))
        return;
    ue_wrap::FVector at{};
    bool read = false;
    OnGT([&] { read = E::TryGetActorLocation(basket, at); });
    if (!read) { ClientInvalid("the basket's place does not read on this client"); return; }
    if (!WalkTo(at)) { ClientInvalid("this client's walk to the basket did not arrive"); return; }
    int own0 = -1;
    bool asked = false;
    OnGT([&] {
        void* const player = coop::players::Registry::Get().Local();
        own0 = ue_wrap::inventory::LivePersonalStoreCount();
        // A mirror's pocket is cancelled and asked of the host: false at once, with the act pending.
        asked = player && (DV::Pocket(player, item) || coop::prop_act_request::dev::PendingId() != 0);
    });
    if (!asked) { ClientInvalid("the drive could not be pocketed"); return; }
    if (!WaitGT("the pocket's grant and the drive in the own inventory", kStepBoundS, [&] {
            return coop::prop_act_request::dev::PendingId() == 0 && ue_wrap::inventory::LivePersonalStoreCount() == own0 + 1;
        })) {
        ClientInvalid("the pocket put no drive in the own inventory");
        return;
    }
    bool opened = false;
    OnGT([&] { opened = CV::Open(basket); });
    if (!opened || !WaitGT("the screen showing the basket", kStepBoundS, [&] { return CV::Viewed() == basket; })) {
        ClientInvalid("openPropInv did not show the basket");
        return;
    }
    std::string why;
    bool pressed = false;
    OnGT([&] { pressed = SelectAndPut(basket, why); });
    if (!pressed) { ClientInvalid(why.c_str()); return; }
    PS::WaitFor("the host's judgment of this client's put", 120, [] { return PutEnded(); });
}

}  // namespace coop::dev::bulk_record_drill::detail
