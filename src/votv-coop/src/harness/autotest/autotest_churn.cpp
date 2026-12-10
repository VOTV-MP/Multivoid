// harness/autotest/autotest_churn.cpp -- TEST-ONLY: the butter churn's crank, pour and take are the host's
// (coop/props/prop_act_churn, two families of prop_act). Armed by churn_drill on both peers (VOTVCOOP_CAN_DIR); the host drops a
// churn in front of itself and the client walks to it with the director. A verdict is an event; a bound passing is INVALID. Verdicts:
// `rig: VERDICT churn|churn-take|churn-return|churn-race|churn-pour|churn-nohand|churn-far PASS|FAIL|INVALID`.
//   churn   The host seeds milk; the client presses its crank once: asked, run on no copy (FAIL at a run ungated), and the
//         host's butter state lands before the host's marker (FAIL where it does not). Reds: churn_tick_send_off, churn_gate_off.
//   take    After the crank the client takes the butter: granted, replayed and pocketed into its own inventory, committed; the
//         host's butter is clear and its world holds no new butter prop. return: the same with churn_pocket_refuse on the client.
//   race    A commit forged with no reservation is refused by prop_act's own commit check (prop_hold::Match, a bad commit: base code,
//         proven by prop_act_selftest and hostile_drill_act's ActBadCommit arm, not churn code, so no red here); the arm reads
//         that the butter is kept. A take asked beside a real one makes one grant, one commit and one refusal. Red: churn_grant_twice.
//   pour, nohand, far   autotest_churn_pour.cpp.

#include "harness/autotest.h"
#include "disc_drills.h"      // co-located private headers (src tree, not include/)
#include "gt_wait.h"
#include "autotest_churn_detail.h"
#include "harness/autotest/meet.h"
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_props.h"
#include "coop/element/registry.h"
#include "coop/net/protocol.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_churn.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_act_state.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace harness::autotest::churn_drill {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
namespace CH = coop::prop_act_churn;
namespace AH = coop::prop_act_host;
namespace AS = coop::prop_act_state;
namespace RQ = coop::prop_act_request;
namespace DM = coop::dev::drill_marker;
using disc_drill::OnGameThread;

// ---- the helpers ----

void* ChurnOf(uint32_t eid) { return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop); }

Churn ReadChurn(void* churn) {
    Churn c;
    int32_t off = -1;
    uint8_t mask = 0;
    if (!churn || !R::FindBoolProperty(R::ClassOf(churn), L"hasButter", off, mask) || off < 0) return c;
    c.butter = (*(static_cast<uint8_t*>(churn) + off) & mask) != 0;
    const int32_t mo = R::FindPropertyOffset(R::ClassOf(churn), L"milkPercent");
    const int32_t so = R::FindPropertyOffset(R::ClassOf(churn), L"speed");
    if (mo < 0 || so < 0) return c;
    c.milk = *reinterpret_cast<const float*>(static_cast<const char*>(churn) + mo);
    c.speed = *reinterpret_cast<const float*>(static_cast<const char*>(churn) + so);
    c.ok = true;
    return c;
}

bool PressAction(void* churn, uint8_t action) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(churn), L"actionOptionIndex"));
    if (!f.valid()) return false;
    f.Set<void*>(L"player", coop::players::Registry::Get().Local());
    f.Set<uint8_t>(L"action", action);
    return ue_wrap::Call(churn, f);
}

bool PressUsedOn(void* churn) {
    ue_wrap::ParamFrame f(R::FindDispatchFunctionCached(R::ClassOf(churn), L"playerUsedOn"));
    if (!f.valid()) return false;
    f.Set<void*>(L"player", coop::players::Registry::Get().Local());
    return ue_wrap::Call(churn, f);
}

namespace {

bool ForgeRequest(uint32_t eid, coop::net::PropActFamily family, uint8_t op, uint16_t id) {
    coop::net::PropActRequestPayload p{};
    p.id = id;
    p.family = static_cast<uint8_t>(family);
    p.eid = eid;
    p.verb[0] = static_cast<char>(op);
    return harness::session_runtime::Session().SendReliableToSlot(0, coop::net::ReliableKind::PropActRequest, &p, sizeof(p));
}

}  // namespace

bool ForgeCrank(uint32_t eid, uint16_t id) { return ForgeRequest(eid, coop::net::PropActFamily::ChurnCrank, 1, id); }

bool ForgeAsk(uint32_t eid, uint8_t op, uint16_t id) { return ForgeRequest(eid, coop::net::PropActFamily::ChurnPour, op, id); }

bool ForgeCommit(uint32_t eid, uint16_t id, uint8_t committed) {
    coop::net::PropActCommitPayload p{};
    p.id = id;
    p.committed = committed;
    p.eid = eid;
    return harness::session_runtime::Session().SendReliableToSlot(0, coop::net::ReliableKind::PropActCommit, &p, sizeof(p));
}

int ButterInInventory() {
    ue_wrap::inventory::LivePersonalStore store;
    if (!ue_wrap::inventory::ReadLivePersonalStore(store)) return -1;
    int n = 0;
    for (const auto& rec : store.records) {
        std::wstring name;
        if (ue_wrap::save_record::RecordName(rec, name) && name == L"butter") ++n;
    }
    return n;
}

// Each prop a butter may be (a food or a plain prop) is asked for its own save record, whose row name says what it is: a
// butter is the record named `butter`, whatever else of the world a count would take in.
int ButterPropsInWorld() {
    int n = 0;
    for (const wchar_t* cls : {L"prop_food_C", L"prop_C"}) {
        for (void* const actor : R::FindObjectsByClass(cls)) {
            ue_wrap::save_record::SaveRecord rec;
            std::wstring name;
            if (R::IsLive(actor) && ue_wrap::save_record::CaptureOwnRecord(actor, rec) &&
                ue_wrap::save_record::RecordName(rec, name) && name == L"butter")
                ++n;
        }
    }
    return n;
}

void Decide(const char* tag, RV::Outcome o, const char* fmt, ...) {
    char text[352] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    PS::Mark("end", std::string(1, o == RV::Outcome::Pass ? 'P' : o == RV::Outcome::Fail ? 'F' : 'I') + " " + text);
    RV::Say(tag, o, "%s", text);
}

// The other peer's signal `name`, unless the run ended first (the other peer said its verdict, which is also this peer's
// end). False then, and on a bound, which says INVALID for both peers.
bool Await(const char* tag, const char* name, int seconds, std::string& text) {
    bool have = false, ended = false;
    std::string end;
    PS::WaitFor(name, seconds, [&] {
        have = PS::Peek(name, text);
        ended = !have && PS::Peek("end", end);
        return have || ended;
    });
    if (!have && !ended) PS::Mark("end", std::string("I no '") + name + "' from the other peer (" + tag + ")");
    return have;
}

namespace {

// The client's puppet stands on the host, so an ask is judged from a body it has.
bool ClientPuppetUp() {
    return WaitGT("the client's puppet on the host", 120, [] {
        coop::RemotePlayer* rp = coop::players::Registry::Get().Puppet(1);
        ue_wrap::FVector eye{};
        return rp && rp->valid() && rp->TryGetEyePosition(eye);
    });
}

// HOST: a churn dropped on the floor in front of the host, and its element id once the lane has enrolled it.
bool DropChurn(uint32_t& eid) {
    void* actor = nullptr;
    bool spawned = false;
    OnGameThread([&] {
        void* const me = coop::players::Registry::Get().Local();
        void* const cls = ue_wrap::item_spawn::LoadedClass(L"prop_butterchurn_C");
        ue_wrap::FVector at{};
        if (!me || !cls || !E::TryGetActorLocation(me, at)) return;
        const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
        const auto d = coop::dev::drill_props::DropOnFloor(me, cls, nullptr, at.X + fwd.X * kAheadCm, at.Y + fwd.Y * kAheadCm, at.Z,
                                                           400.f, 50.f, 20.f, &actor);
        spawned = d == coop::dev::drill_props::Drop::Spawned && actor;
    });
    if (!spawned) return false;
    return WaitGT("the dropped churn enrolled", 30, [&] {
        const EL::ElementId e = actor && R::IsLive(actor) ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
        if (e != EL::kInvalidId) eid = static_cast<uint32_t>(e);
        return e != EL::kInvalidId;
    });
}

}  // namespace

bool HostStart(const char* tag, uint32_t& eid) {
    if (!disc_drill::HostWorldUp()) return false;
    if (!PS::Await("client_ready", 480)) return false;
    if (!WaitGT("the client's slot world-ready", 120, [] { return harness::session_runtime::Session().IsSlotWorldReady(1); })) return false;
    if (!PS::Await("client_near", kStepSec)) return false;
    if (!ClientPuppetUp()) return false;
    if (!DropChurn(eid)) {
        Decide(tag, RV::Outcome::Invalid, "the butter churn could not be dropped on the floor");
        return false;
    }
    UE_LOGI("churn-drill: HOST dropped the churn eid %u", eid);
    PS::Mark("placed", std::to_string(eid));
    std::string text;
    return Await(tag, "copy", kStepSec, text);
}

bool ClientStart(const char* tag, bool walkTo, uint32_t& eid) {
    if (!disc_drill::HostPuppetUp() || !disc_drill::ClientJoined()) return false;
    PS::Mark("client_ready");
    if (!meet::WalkToHost(tag, 300.f)) return false;
    PS::Mark("client_near");
    std::string text;
    if (!Await(tag, "placed", kStepSec, text)) return false;
    eid = static_cast<uint32_t>(std::strtoul(text.c_str(), nullptr, 10));
    if (!WaitGT("the copy of the churn", 60, [&] { return ChurnOf(eid) != nullptr; })) {
        PS::Mark("end", "I the copy of the churn did not come");
        return false;
    }
    if (walkTo) {
        ue_wrap::FVector at{};
        bool read = false;
        OnGameThread([&] {
            void* const p = ChurnOf(eid);
            read = p && E::TryGetActorLocation(p, at);
        });
        if (!read) {
            Decide(tag, RV::Outcome::Invalid, "the churn's copy could not be placed for the walk");
            return false;
        }
        if (!meet::WalkToPoint(tag, at, kReachCm, "the churn")) {
            PS::Mark("end", "I the walk to the churn did not arrive");
            return false;
        }
    }
    PS::Mark("copy");
    return true;
}

// ---- the crank leg ----

bool HostCrankLeg(const char* tag, uint32_t eid) {
    bool seeded = false;
    OnGameThread([&] { seeded = CH::dev::SeedMilk(ChurnOf(eid), kSeedMilk); });
    if (!seeded) {
        Decide(tag, RV::Outcome::Invalid, "the host's churn could not be seeded with milk");
        return false;
    }
    PS::Mark("seeded");
    std::string text;
    if (!Await(tag, "pressed", kStepSec, text)) return false;
    // The client's press was asked: the host's own churn now turns its milk to butter, and the edge is its tick's.
    return WaitGT("the host's churn turns its milk to butter", kStepSec, [&] { return ReadChurn(ChurnOf(eid)).butter; });
}

bool ClientCrankLeg(const char* tag, uint32_t eid) {
    std::string text;
    if (!Await(tag, "seeded", kStepSec, text)) return false;
    if (!WaitGT("the host's seed on the client's copy", kStepSec, [&] {
            const Churn c = ReadChurn(ChurnOf(eid));
            return c.ok && c.milk > 0.f;
        }))
        return false;
    // The press, as the use key ends it, on the client's copy: the family cancels it and asks the host.
    CH::Counts c0, c1;
    bool ran = false;
    Churn before, after;
    OnGameThread([&] {
        void* const copy = ChurnOf(eid);
        before = ReadChurn(copy);
        c0 = CH::Read();
        ran = copy && PressAction(copy, 4);
        after = ReadChurn(copy);
        c1 = CH::Read();
    });
    if (!ran || !before.ok || !after.ok) {
        Decide(tag, RV::Outcome::Invalid, "the churn's crank could not be run on its copy (ran=%d)", ran ? 1 : 0);
        return false;
    }
    if (c1.gateRan > c0.gateRan) {
        Decide(tag, RV::Outcome::Fail, "the client's crank ran on its copy ungated (speed %.2f -> %.2f, count %u): it is asked of the host",
               before.speed, after.speed, c1.gateRan);
        return false;
    }
    if (c1.askedCrank - c0.askedCrank != 1 || after.speed != before.speed) {
        Decide(tag, RV::Outcome::Invalid, "the crank asked the host %u times and changed the copy's speed %.2f -> %.2f",
               c1.askedCrank - c0.askedCrank, before.speed, after.speed);
        return false;
    }
    PS::Mark("pressed");
    return true;
}

// ---- churn ----

void RunChurnHost() {
    uint32_t eid = 0;
    if (!HostStart(kTagChurn, eid) || !HostCrankLeg(kTagChurn, eid)) return;
    bool sent = false;
    OnGameThread([&] { sent = DM::SendToSlot(harness::session_runtime::Session(), 1, DM::Tag::kChurn, kMarkChurn); });
    if (!sent) {
        Decide(kTagChurn, RV::Outcome::Invalid, "the host's marker could not be sent");
        return;
    }
    UE_LOGI("churn-drill: HOST its churn's butter is made; the marker is sent");
    PS::Mark("marked");
    std::string text;
    if (!Await(kTagChurn, "done", kStepSec, text)) return;
    CH::Counts c;
    OnGameThread([&] { c = CH::Read(); });
    Decide(kTagChurn, RV::Outcome::Pass, "the client's one crank was asked and ran on no copy, and the host's tick sent the butter before the marker: %s (tick sent %u)",
           text.c_str(), c.tickSent);
    UE_LOGI("churn-drill: DONE on host");
}

void RunChurnClient() {
    uint32_t eid = 0;
    if (!ClientStart(kTagChurn, true, eid) || !ClientCrankLeg(kTagChurn, eid)) return;
    std::string text;
    if (!Await(kTagChurn, "marked", kStepSec, text)) return;
    if (!WaitGT("the host's marker", kStepSec, [&] { return DM::Count(DM::Tag::kChurn) > 0 && DM::Last(DM::Tag::kChurn) == kMarkChurn; })) {
        PS::Mark("end", "I the host's marker never reached the client");
        return;
    }
    // The marker rides the lane the host's states do, in order: a butter state sent before it has landed.
    uint32_t received = 0;
    Churn copy;
    OnGameThread([&] {
        received = AS::Read().received;
        copy = ReadChurn(ChurnOf(eid));
    });
    if (!copy.butter) {
        Decide(kTagChurn, RV::Outcome::Fail,
               "the host's marker arrived and no butter state had: the client's copy reads butter=%d after %u states", copy.butter ? 1 : 0, received);
        return;
    }
    PS::Mark("done", "the butter state landed first (" + std::to_string(received) + " states received)");
    UE_LOGI("churn-drill: DONE on client");
}

// ---- take and return ----

namespace {

// The inventory and the world as the take leaves them, said by the client: "<pocketed> <inv0> <inv1>".
bool ParseTook(const std::string& t, int& pocketed, int& inv0, int& inv1) {
    return sscanf_s(t.c_str(), "%d %d %d", &pocketed, &inv0, &inv1) == 3;
}

bool ExpectReturn() { return coop::config::ResolveFlag(coop::config_registry::rows::churn_pocket_refuse); }

}  // namespace

void RunTakeHost() {
    const bool ret = coop::config::ResolveEnum(coop::config_registry::rows::churn_drill) == "return";
    const char* const tag = ret ? kTagReturn : kTagTake;
    uint32_t eid = 0;
    if (!HostStart(tag, eid) || !HostCrankLeg(tag, eid)) return;
    int props0 = 0;
    CH::Counts c0;
    OnGameThread([&] {
        props0 = ButterPropsInWorld();
        c0 = CH::Read();
    });
    PS::Mark("butter");
    std::string text;
    if (!Await(tag, "took", kStepSec, text)) return;
    int pocketed = 0, inv0 = 0, inv1 = 0;
    if (!ParseTook(text, pocketed, inv0, inv1)) {
        Decide(tag, RV::Outcome::Invalid, "the client's word '%s' does not parse", text.c_str());
        return;
    }
    // The client's marker, sent after its commit on the one ordered stream: once it has landed the commit is judged.
    if (!WaitGT("the client's marker on the host", kStepSec, [&] { return DM::Last(DM::Tag::kChurn) == kMarkTake; })) return;
    CH::Counts c1;
    Churn host;
    int props1 = 0;
    OnGameThread([&] {
        c1 = CH::Read();
        host = ReadChurn(ChurnOf(eid));
        props1 = ButterPropsInWorld();
    });
    if (!host.ok) {
        Decide(tag, RV::Outcome::Invalid, "the host's churn could not be read");
        return;
    }
    if (ret) {
        if (c1.taken > c0.taken) {
            Decide(tag, RV::Outcome::Fail, "the take was committed though the client's pocket was refused");
            return;
        }
        if (c1.returned - c0.returned != 1 || !host.butter) {
            Decide(tag, RV::Outcome::Fail, "the pocket was refused and the host's churn reads butter=%d after %u returns (wanted 1 and the butter kept)",
                   host.butter ? 1 : 0, c1.returned - c0.returned);
            return;
        }
        if (inv1 != inv0) {
            Decide(tag, RV::Outcome::Fail, "the pocket was refused and the client's inventory went %d -> %d", inv0, inv1);
            return;
        }
    } else {
        if (host.butter || host.milk != 0.f || c1.taken - c0.taken != 1) {
            Decide(tag, RV::Outcome::Fail, "the host's butter stays set after the client's take: butter=%d milk=%.1f, %u confirmations (returned %u)",
                   host.butter ? 1 : 0, host.milk, c1.taken - c0.taken, c1.returned - c0.returned);
            return;
        }
        if (pocketed != 1 || inv1 != inv0 + 1) {
            Decide(tag, RV::Outcome::Fail, "the client's inventory did not rise by one butter: %d -> %d (pocketed=%d)", inv0, inv1, pocketed);
            return;
        }
    }
    if (props1 != props0) {
        Decide(tag, RV::Outcome::Fail, "the host's world holds %d butter props after the take, %d before: the client's butter reached it", props1, props0);
        return;
    }
    if (ret)
        Decide(tag, RV::Outcome::Pass, "the pocket was refused, the commit was 0, the host kept its butter and the client's inventory stayed at %d", inv1);
    else
        Decide(tag, RV::Outcome::Pass, "the take was granted once, pocketed into the client's own inventory (%d -> %d) and committed; the host's butter is clear and its world holds no new butter prop", inv0, inv1);
    UE_LOGI("churn-drill: TAKE DONE on host");
}

void RunTakeClient() {
    const bool ret = coop::config::ResolveEnum(coop::config_registry::rows::churn_drill) == "return";
    const char* const tag = ret ? kTagReturn : kTagTake;
    if (ret && !ExpectReturn()) {
        Decide(tag, RV::Outcome::Invalid, "the return arm needs churn_pocket_refuse on the client");
        return;
    }
    uint32_t eid = 0;
    if (!ClientStart(tag, true, eid) || !ClientCrankLeg(tag, eid)) return;
    if (!WaitGT("the host's butter on the client's copy", kStepSec, [&] { return ReadChurn(ChurnOf(eid)).butter; })) return;
    std::string text;
    if (!Await(tag, "butter", kStepSec, text)) return;
    int inv0 = -1;
    CH::Counts c0, c1;
    bool ran = false;
    OnGameThread([&] {
        inv0 = ButterInInventory();
        c0 = CH::Read();
        void* const copy = ChurnOf(eid);
        ran = copy && PressAction(copy, 7);
        c1 = CH::Read();
    });
    if (inv0 < 0 || !ran) {
        Decide(tag, RV::Outcome::Invalid, "the take could not be run on the client's copy (inventory=%d ran=%d)", inv0, ran ? 1 : 0);
        return;
    }
    if (c1.askedTake - c0.askedTake != 1) {
        Decide(tag, RV::Outcome::Invalid, "the take asked the host %u times: the family's PRE missed it", c1.askedTake - c0.askedTake);
        return;
    }
    // The host's reply closes the ask: a grant replays the copy's own action 7 inside it (its pocket's end is the replay's, and
    // its commit follows at once), a refusal closes it with no replay.
    if (!WaitGT("the host's reply to the take", kStepSec, [&] { return RQ::dev::PendingId() == 0; })) {
        PS::Mark("end", "I the host answered the take with no reply");
        return;
    }
    const CH::Counts c2 = [&] {
        CH::Counts c;
        OnGameThread([&] { c = CH::Read(); });
        return c;
    }();
    if (c2.pocketed + c2.pocketFailed == c0.pocketed + c0.pocketFailed) {
        Decide(tag, RV::Outcome::Fail, "the host refused the take of its butter (the reply closed the ask with no replay)");
        return;
    }
    int inv1 = -1, pocketed = 0;
    bool marked = false;
    OnGameThread([&] {
        inv1 = ButterInInventory();
        pocketed = CH::Read().pocketed - c0.pocketed;
        marked = DM::Send(harness::session_runtime::Session(), DM::Tag::kChurn, kMarkTake);
    });
    if (!marked) {
        Decide(tag, RV::Outcome::Invalid, "the client's marker could not be sent");
        return;
    }
    PS::Mark("took", std::to_string(pocketed) + " " + std::to_string(inv0) + " " + std::to_string(inv1));
    UE_LOGI("churn-drill: TAKE DONE on client (pocketed %d, inventory %d -> %d)", pocketed, inv0, inv1);
}

// ---- race ----

void RunRaceHost() {
    uint32_t eid = 0;
    if (!HostStart(kTagRace, eid) || !HostCrankLeg(kTagRace, eid)) return;
    CH::Counts c0;
    uint32_t bad0 = 0;
    OnGameThread([&] {
        c0 = CH::Read();
        bad0 = AH::TallyOf(AH::Tally::BadCommit);
    });
    PS::Mark("butter");
    std::string text;
    // The forged commit: no reservation stands, so prop_act's own check (prop_hold::Match, not churn code) counts it a bad commit; this
    // reads that the butter is kept, which the base's selftest and the hostile drill's ActBadCommit arm prove at the check itself.
    if (!Await(kTagRace, "forged", kStepSec, text)) return;
    if (!WaitGT("the host's judgement of the forged commit", kStepSec,
                [&] { return AH::TallyOf(AH::Tally::BadCommit) > bad0 || CH::Read().taken > c0.taken; }))
        return;
    CH::Counts c1;
    Churn host;
    OnGameThread([&] {
        c1 = CH::Read();
        host = ReadChurn(ChurnOf(eid));
    });
    if (c1.taken > c0.taken || !host.butter) {
        Decide(kTagRace, RV::Outcome::Fail, "a forged commit with no reservation cleared the host's butter (taken %u, butter=%d)",
               c1.taken - c0.taken, host.butter ? 1 : 0);
        return;
    }
    PS::Mark("forgedOk");
    // The race: a take asked beside the real one, one queue, one grant and one refusal.
    uint32_t granted1 = 0, answered1 = 0;
    OnGameThread([&] {
        granted1 = AH::AnsweredFor(1, coop::net::PropActReason::Granted);
        answered1 = AH::AnsweredTotal(1);
    });
    if (!Await(kTagRace, "raced", kStepSec, text)) return;
    if (!WaitGT("the host's judgement of the two takes", kStepSec,
                [&] { return AH::AnsweredTotal(1) >= answered1 + 2 && CH::Read().taken > c1.taken; }))
        return;
    CH::Counts c2;
    uint32_t granted2 = 0, answered2 = 0;
    OnGameThread([&] {
        c2 = CH::Read();
        host = ReadChurn(ChurnOf(eid));
        granted2 = AH::AnsweredFor(1, coop::net::PropActReason::Granted);
        answered2 = AH::AnsweredTotal(1);
    });
    if (granted2 - granted1 != 1) {
        Decide(kTagRace, RV::Outcome::Fail, "the host granted the same butter %u times to two asks", granted2 - granted1);
        return;
    }
    if (host.butter || c2.taken - c1.taken != 1 || answered2 - answered1 - (granted2 - granted1) != 1) {
        Decide(kTagRace, RV::Outcome::Fail, "two takes asked together ended with butter=%d, %u committed, %u refused (wanted clear, 1, 1)",
               host.butter ? 1 : 0, c2.taken - c1.taken, answered2 - answered1 - (granted2 - granted1));
        return;
    }
    Decide(kTagRace, RV::Outcome::Pass,
           "a forged commit with no reservation was refused and the butter kept; two takes asked together made one grant, one commit and one refusal");
    UE_LOGI("churn-drill: RACE DONE on host");
}

void RunRaceClient() {
    uint32_t eid = 0;
    if (!ClientStart(kTagRace, true, eid) || !ClientCrankLeg(kTagRace, eid)) return;
    if (!WaitGT("the host's butter on the client's copy", kStepSec, [&] { return ReadChurn(ChurnOf(eid)).butter; })) return;
    std::string text;
    if (!Await(kTagRace, "butter", kStepSec, text)) return;
    bool forged = false;
    OnGameThread([&] { forged = ForgeCommit(eid, kForgedId, 1); });
    if (!forged) {
        Decide(kTagRace, RV::Outcome::Invalid, "the forged commit could not be sent");
        return;
    }
    PS::Mark("forged");
    if (!Await(kTagRace, "forgedOk", kStepSec, text)) return;
    CH::Counts c0, c1;
    bool ran = false, second = false;
    OnGameThread([&] {
        c0 = CH::Read();
        void* const copy = ChurnOf(eid);
        // The real take is asked first; the forged ask for the same butter follows it on the one ordered stream.
        ran = copy && PressAction(copy, 7);
        second = ran && ForgeAsk(eid, kOpTake, kForgedId2);
        c1 = CH::Read();
    });
    if (!ran || !second || c1.askedTake - c0.askedTake != 1) {
        Decide(kTagRace, RV::Outcome::Invalid, "the two takes could not be asked together (ran=%d, second=%d, asked %u)", ran ? 1 : 0,
               second ? 1 : 0, c1.askedTake - c0.askedTake);
        return;
    }
    PS::Mark("raced");
    // The real take's commit ends its ask; the drill ends with it.
    if (!WaitGT("the host's reply to the real take", kStepSec, [&] { return RQ::dev::PendingId() == 0; })) return;
    UE_LOGI("churn-drill: RACE DONE on client");
}

}  // namespace harness::autotest::churn_drill

namespace harness::autotest {

DWORD WINAPI ChurnDrillThread(LPVOID /*arg*/) {
    namespace D = churn_drill;
    const std::string arm = coop::config::ResolveEnum(coop::config_registry::rows::churn_drill);
    const char* const tag = arm == "take"     ? D::kTagTake
                            : arm == "return" ? D::kTagReturn
                            : arm == "race"   ? D::kTagRace
                            : arm == "pour"   ? D::kTagPour
                            : arm == "nohand" ? D::kTagNoHand
                            : arm == "far"    ? D::kTagFar
                                              : D::kTagChurn;
    coop::dev::drill_marker::Enable();
    if (!peer_signal::Begin(tag)) return 0;
    const bool client = IsClientRole();
    if (arm == "take" || arm == "return") {
        if (client) D::RunTakeClient(); else D::RunTakeHost();
    } else if (arm == "race") {
        if (client) D::RunRaceClient(); else D::RunRaceHost();
    } else if (arm == "pour") {
        if (client) D::RunPourClient(); else D::RunPourHost();
    } else if (arm == "nohand") {
        if (client) D::RunNoHandClient(); else D::RunNoHandHost();
    } else if (arm == "far") {
        if (client) D::RunFarClient(); else D::RunFarHost();
    } else {
        if (client) D::RunChurnClient(); else D::RunChurnHost();
    }
    return 0;
}

}  // namespace harness::autotest
