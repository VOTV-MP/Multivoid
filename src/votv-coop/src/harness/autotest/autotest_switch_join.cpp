// harness/autotest/autotest_switch_join.cpp -- TEST-ONLY: the switch drill's refuse, record and join arms (see autotest_switch.cpp).
//   refuse  The host drops a lamp beside itself and the client walks away from it with the director, past what the judge
//         allows; there it forges a PropActRequest of the Switch family asking the lamp on: the host must refuse it once (out of
//         reach), grant none, keep its lamp off, and the client must be told the refusal's reason. Red: prop_act_reach_off.
//   remote  The same walk with a wall light; there the client takes a TV remote into its hand, links it to that light by
//         its left click and presses it by the remote's right click: it must be granted and the host's light lit. Reds:
//         prop_act_remote_reach_off, prop_act_remote_resend_off. remote_other links the remote to a second wall light and
//         forges the ask for the first: it must be refused as out of reach. Red: prop_act_remote_key_off.
//   record  A client writes its lamp's switch on and publishes the copy's save record: at the record's land the host's lamp
//         must still be off and no state told, the bit being the state kind's. Red: fieldmask_off, the record lane's keep.
//   join    With the rig's --rejoin. The host cuts the returning client a world and only then switches the cast on, so the
//         snapshot alone carries it; FAIL at the ready edge where it sent fewer states than the cast, else each copy must
//         read the host's (VOTVCOOP_SWITCH_DRILL_REJOIN=1 for the second life). Red: prop_act_snapshot_off.
//   Verdicts: `rig: VERDICT switch-refuse|switch-remote|switch-remote-other|switch-record|switch-join PASS|FAIL|INVALID`.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_switch_detail.h"
#include "rejoin_steps.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/dev/drill_hand.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/protocol.h"
#include "coop/player/hand_item.h"
#include "coop/player/hand_record_sync.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_act_switch.h"
#include "coop/save/save_transfer.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_nav.h"
#include "ue_wrap/engine/hit_result.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>

namespace harness::autotest::switch_drill {

namespace DM = coop::dev::drill_marker;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace SW = coop::prop_act_switch;
namespace RQ = coop::prop_act_request;
namespace AS = coop::prop_act_state;
using disc_drill::OnGameThread;

// ---- refuse ----

namespace {

float Dist3(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

constexpr const wchar_t* kRemoteClass = L"prop_tvremote_C";   // the remote arms' item, its list_props row `tvremote`
constexpr size_t kRemoteCast = 2;   // the wall light: a remote's own filter lists it, so its click can link it

const char* TagOf(Remote remote) {
    return remote == Remote::No ? kTagRefuse : remote == Remote::Linked ? kTagRemote : kTagRemoteOther;
}

// The TV remote's own `objectKey`, empty where it does not read.
std::wstring RemoteLinkOf(void* remote) {
    const int32_t off = remote ? R::FindPropertyOffset(R::ClassOf(remote), L"objectKey") : -1;
    return off < 0 ? std::wstring() : R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const char*>(remote) + off));
}

// CLIENT: the TV remote into this hand, linked to `linkEid`'s copy by its own left click, the hit that click reads written
// first (this client stands far from the copy). False with the verdict said.
bool LinkRemote(const char* tag, uint32_t linkEid) {
    bool held = false;
    OnGameThread([&] {
        held = coop::dev::drill_hand::TakeIntoHandNow(L"tvremote", kRemoteClass, nullptr, L"switch-drill-remote");
    });
    if (!held || !WaitGT("the TV remote announced", kStepSec, [] { return coop::hand_item::OwnAnnounced(kRemoteClass); })) {
        Decide(tag, RV::Outcome::Invalid, "the TV remote could not be put in the client's hand");
        return false;
    }
    bool linked = false;
    OnGameThread([&] {
        void* const me = coop::players::Registry::Get().Local();
        void* const remote = coop::hand_item::LocalHandActor();
        void* const copy = PropOf(linkEid);
        ue_wrap::FVector at{};
        if (!me || !remote || !copy || !E::TryGetActorLocation(copy, at) ||
            !ue_wrap::hit_result::WriteField(me, L"hitResult", copy, E::RootComponentOf(copy), at))
            return;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(remote), L"playerHandUse_LMB"));
        if (!f.valid() || !f.Set<void*>(L"player", me) || !ue_wrap::Call(remote, f)) return;
        const std::wstring key = ue_wrap::prop::GetInteractableKeyString(copy);
        linked = !key.empty() && ::_wcsicmp(RemoteLinkOf(remote).c_str(), key.c_str()) == 0;
    });
    if (!linked) Decide(tag, RV::Outcome::Invalid, "the remote's left click did not link it to the wall light's copy");
    return linked;
}

// CLIENT: the remote's own right click, which presses the prop it is linked to, and the host's answer to that press. False
// with the verdict said.
bool PressRemote(const char* tag, uint32_t eid, int& granted, int& reason) {
    SW::Counts was{};
    uint32_t refused = 0;
    bool ran = false;
    OnGameThread([&] {
        was = SW::Read();
        refused = RQ::dev::RefusedCount(coop::net::PropActReason::Reach);
        void* const me = coop::players::Registry::Get().Local();
        void* const remote = coop::hand_item::LocalHandActor();
        if (!me || !remote) return;
        ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(remote), L"playerHandUse_RMB"));
        ran = f.valid() && f.Set<void*>(L"player", me) && ue_wrap::Call(remote, f);
    });
    uint32_t asked = was.asked;
    OnGameThread([&] { asked = SW::Read().asked; });
    if (!ran || asked == was.asked) {
        Decide(tag, RV::Outcome::Invalid, "the remote's right click asked nothing of the host");
        return false;
    }
    if (!WaitGT("the host's answer to the remote's press", kStepSec, [&] {
            const SW::Counts c = SW::Read();
            return c.replies > was.replies && c.lastReplyEid == eid;
        })) {
        PS::Mark("end", "I the host answered nothing for the remote's press");
        return false;
    }
    bool tooFar = false;
    OnGameThread([&] { tooFar = RQ::dev::RefusedCount(coop::net::PropActReason::Reach) != refused; });
    granted = tooFar ? 0 : 1;
    reason = tooFar ? static_cast<int>(coop::net::PropActReason::Reach) : 0;
    return true;
}

}  // namespace

void RunRefuseHost(Remote remote) {
    const char* const tag = TagOf(remote);
    const size_t cast = remote == Remote::No ? 0 : kRemoteCast;
    if (!disc_drill::HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", 120, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return;
    if (!ClientPuppetUp()) return;
    // The lamp stands on the floor the host stands on; the client walks away from it, not the lamp from the client.
    uint32_t eid = 0;
    if (!DropAt(cast, kAheadCm, 0.f, eid)) {
        Decide(tag, RV::Outcome::Invalid, "the lamp could not be dropped on the floor");
        return;
    }
    // remote_other: the remote is linked to a second wall light, not the one asked.
    uint32_t linkEid = eid;
    if (remote == Remote::Other && !DropAt(cast, kAheadCm, kApartCm, linkEid)) {
        Decide(tag, RV::Outcome::Invalid, "the second wall light could not be dropped on the floor");
        return;
    }
    ue_wrap::FVector lamp{};
    bool placed = false, wasOn = false;
    HostCount h0;
    OnGameThread([&] {
        void* const p = PropOf(eid);
        placed = p && E::TryGetActorLocation(p, lamp);
        wasOn = ReadSw(SwitchedOf(eid, cast), cast).on;
        h0 = ReadHost();
    });
    if (!placed || wasOn) {
        Decide(tag, RV::Outcome::Invalid, "the dropped lamp could not be placed, or it stands switched on");
        return;
    }
    UE_LOGI("switch-drill: HOST dropped the lamp eid %u beside itself", eid);
    uint32_t words = 0;
    OnGameThread([&] { words = DM::Count(DM::Tag::kSwitchSmoke); });
    PS::Mark("placed", std::to_string(eid) + " " + std::to_string(linkEid));
    std::string walked;
    if (!Await(tag, "away", kWalkSec, walked)) return;
    // The judge measures from the client's puppet here: the ask is forged once that body stands past what it allows.
    float puppetCm = 0.f;
    if (!WaitGT("the client's puppet far from the lamp", kStepSec, [&] {
            coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(1);
            ue_wrap::FVector at{};
            if (!rp || !rp->valid() || !rp->GetActor() || !E::TryGetActorLocation(rp->GetActor(), at)) return false;
            puppetCm = Dist3(at, lamp);
            return puppetCm >= kMinAwayCm;
        })) {
        PS::Mark("end", "I the client's puppet did not reach the far place on the host");
        return;
    }
    UE_LOGI("switch-drill: HOST sees the client's puppet %.0f cm from the lamp (client measured %s cm)", puppetCm, walked.c_str());
    // The judge reads the link off the host's record of the sender's hand. The client's word is behind its record on the one
    // ordered lane, so once it is here and no record waits, what the host holds of that hand is what it will judge by. A
    // remote_other ask proves the key compare only where that record names the other lamp.
    if (remote != Remote::No) {
        if (!WaitGT("the client's word behind its remote's record", kStepSec, [&] {
                return DM::Count(DM::Tag::kSwitchSmoke) > words && coop::hand_item::HeldClassIs(1, kRemoteClass) &&
                       coop::hand_record_sync::Settled(1);
            })) {
            PS::Mark("end", "I the host never had the client's word behind its remote's record");
            return;
        }
        bool linked = false;
        OnGameThread([&] {
            const auto* const rec = coop::hand_record_sync::StoredRecord(1);
            const std::wstring key = ue_wrap::prop::GetInteractableKeyString(PropOf(linkEid));
            linked = rec && rec->names.size() > 1 && !rec->names[1].empty() && !key.empty() &&
                     ::_wcsicmp(rec->names[1][0].c_str(), key.c_str()) == 0;
        });
        if (remote == Remote::Other && !linked) {
            Decide(tag, RV::Outcome::Invalid, "the host's record of the client's remote does not name the other lamp");
            return;
        }
    }
    PS::Mark("far");
    std::string said;
    if (!Await(tag, "answered", kStepSec, said)) return;
    // The client's word: its copy's state, then the reply it took to the forged ask (granted, PropActReason).
    Sw host, client;
    int granted = -1, reason = -1;
    HostCount h1;
    OnGameThread([&] {
        host = ReadSw(SwitchedOf(eid, cast), cast);
        h1 = ReadHost();
    });
    if (!host.ok || !ParseSw(said, client) || sscanf_s(said.c_str(), "%*d %*d %d %d", &granted, &reason) != 2) {
        Decide(tag, RV::Outcome::Invalid, "the lamp's switch could not be read on the host or from the client's word '%s'", said.c_str());
        return;
    }
    if (remote == Remote::Linked) {
        if (host.on && h1.granted - h0.granted == 1 && granted == 1)
            Decide(tag, RV::Outcome::Pass,
                   "the ask from %.0f cm away with a TV remote linked to the lamp was granted once and lit the host's lamp", puppetCm);
        else
            Decide(tag, RV::Outcome::Fail,
                   "the ask from %.0f cm away with a TV remote linked to the lamp left it %s (asks granted=%u refused=%u, the client "
                   "was told granted=%d reason=%d)", puppetCm, host.on ? "on" : "off", h1.granted - h0.granted,
                   h1.refused - h0.refused, granted, reason);
        return;
    }
    if (host.on) {
        Decide(tag, RV::Outcome::Fail,
               "the forged ask from %.0f cm away switched the host's lamp on (asks granted=%u)", puppetCm, h1.granted - h0.granted);
        return;
    }
    if (h1.refused - h0.refused != 1 || h1.granted != h0.granted) {
        Decide(tag, RV::Outcome::Fail, "the forged ask was refused %u times and granted %u times (wanted once and never)",
               h1.refused - h0.refused, h1.granted - h0.granted);
        return;
    }
    if (granted != 0 || reason != static_cast<int>(coop::net::PropActReason::Reach)) {
        Decide(tag, RV::Outcome::Fail, "the host refused the forged ask and the client was told granted=%d reason=%d (wanted 0 and reach)",
               granted, reason);
        return;
    }
    Decide(tag, RV::Outcome::Pass,
           "the forged ask from %.0f cm away was refused once as out of reach, the client was told so, and the host's lamp stayed off",
           puppetCm);
    UE_LOGI("switch-drill: REFUSE DONE on host");
}

void RunRefuseClient(Remote remote) {
    const char* const tag = TagOf(remote);
    const size_t cast = remote == Remote::No ? 0 : kRemoteCast;
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return;
    PS::Mark("client_ready");
    std::string text;
    if (!Await(tag, "placed", kStepSec, text)) return;
    const std::vector<std::string> words = Words(text);
    if (words.size() != 2) {
        Decide(tag, RV::Outcome::Invalid, "the host's placed text '%s' does not parse", text.c_str());
        return;
    }
    const uint32_t eid = static_cast<uint32_t>(std::strtoul(words[0].c_str(), nullptr, 10));
    const uint32_t linkEid = static_cast<uint32_t>(std::strtoul(words[1].c_str(), nullptr, 10));
    if (!WaitGT("the copy of the lamp", 60, [&] { return SwitchedOf(eid, cast) != nullptr && PropOf(linkEid) != nullptr; })) {
        PS::Mark("end", "I the copy of the lamp did not come");
        return;
    }
    // The walk away, by the director to a navmesh point past what the judge allows from the lamp.
    ue_wrap::FVector lamp{};
    ue_wrap::FVector goal{};
    bool read = false;
    bool found = false;
    OnGameThread([&] {
        void* const p = PropOf(eid);
        void* const me = coop::players::Registry::Get().Local();
        read = p && me && E::TryGetActorLocation(p, lamp);
        const float dir[4][2] = {{1.f, 0.f}, {-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f}};
        for (const auto& d : dir) {
            ue_wrap::FVector at{};
            // A goal counts when the walk's stop short of it (kReachCm and the director's own slack) still ends past kMinAwayCm.
            if (read && !found &&
                E::ProjectToNav(me, {lamp.X + d[0] * kAwayCm, lamp.Y + d[1] * kAwayCm, lamp.Z}, {1000.f, 1000.f, 20000.f}, &at) &&
                Dist3(at, lamp) >= kMinAwayCm + kStopSlackCm) {
                goal = at;
                found = true;
            }
        }
    });
    if (!read) {
        Decide(tag, RV::Outcome::Invalid, "the lamp's copy could not be placed for the walk away");
        return;
    }
    if (!found) {
        Decide(tag, RV::Outcome::Invalid, "no navmesh point at least %.0f cm from the lamp to walk this client to",
               kMinAwayCm + kStopSlackCm);
        return;
    }
    const bool arrived = meet::WalkToPoint(tag, goal, kReachCm, "away from the lamp");
    float awayCm = 0.f;
    OnGameThread([&] {
        ue_wrap::FVector at{};
        void* const me = coop::players::Registry::Get().Local();
        if (me && E::TryGetActorLocation(me, at)) awayCm = Dist3(at, lamp);
    });
    if (!arrived) {
        Decide(tag, RV::Outcome::Invalid, "the walk away from the lamp did not arrive: it stopped %.0f cm from the lamp", awayCm);
        return;
    }
    if (awayCm < kMinAwayCm) {
        Decide(tag, RV::Outcome::Invalid, "the walk ended %.0f cm from the lamp, short of the %.0f cm that is past the judge's reach",
               awayCm, kMinAwayCm);
        return;
    }
    // The director empties a hand before a walk, so the remote is taken and linked once it is over. The word goes once the
    // link's record is sent.
    if (remote != Remote::No) {
        if (!LinkRemote(tag, linkEid)) return;
        bool said = false;
        if (WaitGT("the remote's record sent", kStepSec, [] { return !coop::hand_record_sync::LaneCountsNow().ownPending; }))
            OnGameThread([&] { said = DM::Send(harness::session_runtime::Session(), DM::Tag::kSwitchSmoke, 1); });
        if (!said) {
            Decide(tag, RV::Outcome::Invalid, "the client's word behind its remote's record could not be sent");
            return;
        }
    }
    char away[32];
    std::snprintf(away, sizeof(away), "%.0f", awayCm);
    UE_LOGI("switch-drill: CLIENT stands %s cm from the lamp", away);
    PS::Mark("away", away);
    if (!Await(tag, "far", kStepSec, text)) return;
    if (remote == Remote::Linked) {
        int granted = 0, reason = 0;
        if (!PressRemote(tag, eid, granted, reason)) return;
        Sw pressed;
        OnGameThread([&] { pressed = ReadSw(SwitchedOf(eid, cast), cast); });
        PS::Mark("answered", SwText(pressed) + " " + std::to_string(granted) + " " + std::to_string(reason));
        UE_LOGI("switch-drill: REFUSE DONE on client");
        return;
    }
    // The ask no press made, forged as a raw request: its reply matches no pending ask, so the stale-reply seam holds it.
    uint32_t stale0 = 0;
    OnGameThread([&] { stale0 = RQ::dev::LastStaleReply().count; });
    if (!ForgeAsk(eid, true, kForgedId)) {
        Decide(tag, RV::Outcome::Invalid, "the forged PropActRequest could not be sent");
        return;
    }
    UE_LOGI("switch-drill: CLIENT forged a PropActRequest on for eid %u", eid);
    RQ::dev::LastReply reply;
    if (!WaitGT("the host's answer to the forged ask", kStepSec, [&] {
            reply = RQ::dev::LastStaleReply();
            return reply.count > stale0 && reply.id == kForgedId;
        })) {
        PS::Mark("end", "I the host answered nothing for the forged ask");
        return;
    }
    Sw now;
    OnGameThread([&] { now = ReadSw(SwitchedOf(eid, cast), cast); });
    PS::Mark("answered", SwText(now) + " " + std::to_string(static_cast<int>(reply.granted)) + " " + std::to_string(static_cast<int>(reply.reason)));
    UE_LOGI("switch-drill: REFUSE DONE on client");
}

// ---- record ----

namespace {

// The host's read at the land of a client's record on the lamp, inside the record lane's apply: the one moment the record's
// own write and the host's keep of the lane's bit have both happened and nothing else has run.
std::wstring g_recordKey;
bool g_recordLanded = false;
Sw g_recordAtLand;

void OnRecordLand(void* actor, const std::wstring& key) {
    if (g_recordLanded || key != g_recordKey) return;
    g_recordAtLand = ReadSw(actor, 0);
    g_recordLanded = true;
}

}  // namespace

// Clears the land observer on every way out of RunRecordHost.
struct LandObserverScope {
    ~LandObserverScope() {
        OnGameThread([] { coop::prop_save_data::dev::SetLandObserver(nullptr); });
    }
};

void RunRecordHost() {
    if (!disc_drill::HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    if (!WaitGT("the client's slot world-ready", 120, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return;
    uint32_t eid = 0;
    if (!DropAt(0, kAheadCm, 0.f, eid)) {
        Decide(kTagRecord, RV::Outcome::Invalid, "the desk lamp could not be dropped on the floor");
        return;
    }
    Sw was;
    HostCount h0;
    const LandObserverScope observer;
    OnGameThread([&] {
        void* const lamp = SwitchedOf(eid, 0);
        was = ReadSw(lamp, 0);
        AS::Changed(lamp);   // the lamp's off is told once, so a later `upd` of the record's load tells nothing new
        h0 = ReadHost();
        g_recordKey = ue_wrap::prop::GetKeyString(lamp);
        g_recordLanded = false;
        coop::prop_save_data::dev::SetLandObserver(&OnRecordLand);
    });
    if (!was.ok || was.on || g_recordKey.empty()) {
        Decide(kTagRecord, RV::Outcome::Invalid, "the dropped lamp reads on=%d (wanted off) or holds no key", was.on ? 1 : 0);
        return;
    }
    UE_LOGI("switch-drill: HOST dropped the desk lamp eid %u key '%ls'", eid, g_recordKey.c_str());
    PS::Mark("placed", std::to_string(eid));
    std::string text;
    if (!Await(kTagRecord, "published", kStepSec, text)) return;
    // The land of the client's record is the event; the verdict is what the host's lamp read inside it.
    if (!WaitGT("the client's record landing on the host", kStepSec, [] { return g_recordLanded; })) {
        PS::Mark("end", "I the client's record never landed on the host");
        return;
    }
    HostCount h1;
    OnGameThread([&] { h1 = ReadHost(); });
    if (g_recordAtLand.on) {
        Decide(kTagRecord, RV::Outcome::Fail, "the client's record switched the host's lamp on: the record lane wrote the switch's own bit");
        return;
    }
    if (h1.changes != h0.changes) {
        Decide(kTagRecord, RV::Outcome::Fail, "the host told %u state(s) of its lamp with the client's record, though it reads off", h1.changes - h0.changes);
        return;
    }
    Decide(kTagRecord, RV::Outcome::Pass, "the client's record, which carried its lamp switched on, left the host's lamp off and sent no state");
    UE_LOGI("switch-drill: RECORD DONE on host");
}

void RunRecordClient() {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return;
    PS::Mark("client_ready");
    std::string text;
    if (!Await(kTagRecord, "placed", kStepSec, text)) return;
    const uint32_t eid = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    if (!WaitGT("the copy of the lamp", 60, [&] { return SwitchedOf(eid, 0) != nullptr; })) {
        PS::Mark("end", "I the copy of the lamp did not come");
        return;
    }
    // The copy's own switch written, and its record sent as a drop or a pickup sends it.
    bool forced = false, published = false;
    OnGameThread([&] {
        void* const lamp = SwitchedOf(eid, 0);
        const std::wstring key = ue_wrap::prop::GetKeyString(lamp);
        forced = ForceSw(lamp, 0, true) && ReadSw(lamp, 0).on;
        published = forced && !key.empty() && coop::prop_save_data::Publish(&harness::session_runtime::Session(), lamp, key);
    });
    if (!forced || !published) {
        Decide(kTagRecord, RV::Outcome::Invalid, "the client's copy could not be switched on and its record published (forced=%d, published=%d)",
               forced ? 1 : 0, published ? 1 : 0);
        return;
    }
    UE_LOGI("switch-drill: CLIENT published the record of its lamp, switched on, eid %u", eid);
    PS::Mark("published");
    UE_LOGI("switch-drill: RECORD DONE on client");
}

// ---- join ----

void RunJoinHost() {
    if (!disc_drill::HostWorldUp()) return;
    if (!PS::Await("client_ready", 480)) return;
    uint32_t eids[kCastCount] = {};
    if (!DropAll(eids)) return;
    PS::Mark("dropped", EidsText(eids));
    if (!PS::Await("client_done", kStepSec)) return;
    const uint32_t gen = rejoin::FirstLifeGen();
    uint32_t captures0 = 0, snap0 = 0;
    OnGameThread([&] {
        captures0 = coop::save_transfer::WorldCapturesFor(1);
        snap0 = AS::SnapshotSentOf(SW::kStateKind);
    });
    PS::Mark("host_ack");
    // The returning client's world is cut before the cast is switched on, so no save carries the change: it reaches the
    // joiner through the lane alone.
    if (!PS::WaitFor("the client's first life gone from slot 1", 300, [gen] {
            auto& s = harness::session_runtime::Session();
            return !s.IsSlotConnected(1) || s.peerGenerationForSlot(1) != gen;
        }))
        return;
    if (!WaitGT("the host cuts the returning client's world", 300, [&] {
            return coop::save_transfer::WorldTakenFor(1) && coop::save_transfer::WorldCapturesFor(1) > captures0;
        }))
        return;
    // The host's own presses, on its own copies, by the verb: each lands and goes to every client there is. A switch a prop
    // already holds on is not pressed again, and the plate's level is stepped once.
    bool pressed = true;
    std::string states;
    OnGameThread([&] {
        for (size_t k = 0; k < kPressCount; ++k) {
            const Press& pr = kPresses[k];
            const Cast& c = kCast[pr.prop];
            void* const prop = PropOf(eids[pr.prop]);
            void* const sw = SwitchedOf(eids[pr.prop], pr.prop);
            const bool step = c.level && pr.action == kStepAction;
            if (!prop || !sw || (!step && ReadSw(sw, pr.prop).on)) continue;
            pressed = pressed && PressAction(c.tripod ? sw : prop, pr);
        }
        for (size_t i = 0; i < kCastCount; ++i) {
            const Sw s = ReadSw(SwitchedOf(eids[i], i), i);
            pressed = pressed && s.ok && s.on;
            states += (states.empty() ? "" : " ") + std::to_string(eids[i]) + ":" + std::to_string(s.on ? 1 : 0) + ":" +
                      std::to_string(s.level);
        }
    });
    if (!pressed) {
        Decide(kTagJoin, RV::Outcome::Invalid, "the host's cast could not be switched on after the cut");
        return;
    }
    UE_LOGI("switch-drill: HOST switched the cast on after the cut of the returning client's world: %s", states.c_str());
    uint32_t atEdge = 0;
    if (!rejoin::AwaitNextLifeReady(gen, [&] { atEdge = AS::SnapshotSentOf(SW::kStateKind) - snap0; })) return;
    UE_LOGI("switch-drill: HOST the rejoined client's world is up; %u switch state(s) sent at its edge", atEdge);
    // Decided at the edge: the cast on at the ready edge and fewer than its size told to the joiner cannot change later.
    if (atEdge < kCastCount) {
        Decide(kTagJoin, RV::Outcome::Fail, "the host's cast was on at the client's ready edge and the host sent the joiner %u switch states", atEdge);
        return;
    }
    PS::Mark("edge", std::to_string(atEdge) + " " + states);
    std::string done;
    if (!Await(kTagJoin, "rejoin_done", kStepSec, done)) return;
    if (done[0] == 'P')
        Decide(kTagJoin, RV::Outcome::Pass, "the rejoined client's copies read the host's state of the cast switched on after the cut of its world (%u states sent at its edge)", atEdge);
    UE_LOGI("switch-drill: JOIN DONE on host");
}

void RunJoinClient() {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return;
    PS::Mark("client_ready");
    std::string text;
    if (!Await(kTagJoin, "dropped", kStepSec, text)) return;
    PS::Mark("client_done");
    PS::Await("host_ack", 60);
    rejoin::LeaveForRejoin("switch drill: life 1 leaves for the rejoin");
    UE_LOGI("switch-drill: DONE on client");
}

void RunRejoin() {
    if (!disc_drill::HostPuppetUp()) return;
    std::string text;
    if (!Await(kTagJoin, "edge", kStepSec, text)) return;
    // The edge text: the count of states the host sent, then each prop as eid:on:level.
    const std::vector<std::string> words = Words(text);
    unsigned sent = 0;
    uint32_t eids[kCastCount] = {};
    Sw want[kCastCount];
    bool parsed = words.size() == kCastCount + 1 && sscanf_s(words[0].c_str(), "%u", &sent) == 1;
    for (size_t i = 0; parsed && i < kCastCount; ++i) {
        unsigned e = 0;
        int on = 0, level = 0;
        parsed = sscanf_s(words[i + 1].c_str(), "%u:%d:%d", &e, &on, &level) == 3;
        eids[i] = e;
        want[i].ok = true;
        want[i].on = on != 0;
        want[i].level = level;
    }
    if (!parsed) {
        Decide(kTagJoin, RV::Outcome::Invalid, "the host's edge text '%s' does not parse", text.c_str());
        return;
    }
    // The ordered channel brought the snapshot: every switch state the host sent at the edge has arrived as a joiner's and none waits
    // for a copy (the counts are the switch kind's alone: a chest or a bee box in the world is no term of it).
    if (!WaitGT("the host's snapshot received and none held", kStepSec, [&] {
            return AS::SnapshotTakenOf(SW::kStateKind) >= sent && AS::HeldOf(SW::kStateKind) == 0;
        }) ||
        !CopiesUp(eids)) {
        PS::Mark("end", "I the snapshot or the copies did not come");
        return;
    }
    for (size_t i = 0; i < kCastCount; ++i) {
        Sw got;
        OnGameThread([&] { got = ReadSw(SwitchedOf(eids[i], i), i); });
        UE_LOGI("switch-drill: REJOIN the %s's copy reads on=%d level=%d (the host's: on=%d level=%d)", kCast[i].name,
                got.on ? 1 : 0, got.level, want[i].on ? 1 : 0, want[i].level);
        if (!(got == want[i])) {
            Decide(kTagJoin, RV::Outcome::Fail,
                   "the host's %s was on=%d level=%d at the client's ready edge and the joiner's copy reads on=%d level=%d",
                   kCast[i].name, want[i].on ? 1 : 0, want[i].level, got.on ? 1 : 0, got.level);
            PS::Mark("rejoin_done", "F");
            return;
        }
    }
    // The host's snapshot changed the copies of the cast, which is no press this client saw: nothing of it was clicked.
    uint32_t clicks = 0;
    OnGameThread([&] { clicks = SW::Read().clicks; });
    if (clicks != 0) {
        Decide(kTagJoin, RV::Outcome::Fail,
               "the joiner's copies took the host's states of the cast and played %u click(s) for switches it never saw pressed", clicks);
        PS::Mark("rejoin_done", "F");
        return;
    }
    PS::Mark("rejoin_done", "P");
    UE_LOGI("switch-drill: REJOIN DONE (%u click(s) played for the join's states)", clicks);
}

}  // namespace harness::autotest::switch_drill
