// coop/dev/pack_drill_client.cpp -- the CLIENT's half of the backpack hand-over drill, both lives; see
// coop/dev/pack_drill.h.

#include "pack_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/dev/drill_packs.h"
#include "coop/dev/drill_peer.h"
#include "coop/dev/drill_wearables.h"
#include "coop/items/player_inventory_sync.h"
#include "coop/net/fake_link_steps.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/props/container_act_request.h"
#include "coop/props/container_birth.h"
#include "coop/props/prop_drive_stream.h"

#include "ue_wrap/actors/begin_equipment.h"
#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

namespace coop::dev::pack_drill::detail {
namespace {

namespace E    = ue_wrap::engine;
namespace ci   = ue_wrap::container_inventory;
namespace inv  = ue_wrap::inventory;
namespace SR   = ue_wrap::save_record;
namespace CAR  = coop::props::container_act_request;
namespace DIR  = coop::director;
namespace DP   = coop::dev::drill_packs;
namespace PEER = coop::dev::drill_peer;
namespace WEAR = coop::dev::drill_wearables;
namespace RV   = coop::rig_verdict;

constexpr float kWalkReachCm = 140.f;   // inside the act's reach of the pack
constexpr int   kWalkDeadlineS = 60;
constexpr int   kRaceLagMs = 400;       // the second guest's sends, so its ask is on its way when the pack ends
constexpr int   kBoxesPerTick = 4;
constexpr int   kMaxBoxes = 400;
constexpr const char* kHeldAnswered = "pack_handover: held profile answered";

enum class Step : uint8_t {
    Settle, Find, Walk, Go, Reply, Filed, HeldWait, HeldStored, Covered, KeptDone, Drop, Seen, Again, Fill, Back, Done
};
Step     g_step = Step::Settle;
uint64_t g_stepMs = 0;
uint64_t g_nextMs = 0;
int      g_round = 1;   // putdown and refused: which of the two uses
std::wstring g_key;
ue_wrap::CachedObjRef g_mirror;
std::shared_ptr<DIR::BackgroundWalk> g_walk;
uint64_t g_refusals = 0;   // refusal lines said before the use
uint64_t g_logFrom = 0;    // this peer's log at the use
DP::ListFill g_fill;

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
void Waiting(uint64_t bound, const char* what) {
    if (::GetTickCount64() - g_stepMs > bound) Verdict(RV::Outcome::Invalid, "client: %s", what);
}
void Invalid(const char* why) { Verdict(RV::Outcome::Invalid, "client: %s", why); }

int Slot() { return static_cast<int>(coop::players::Registry::Get().LocalPeerId()); }

// What this player's lists hold of the pack; false while they do not read.
bool Own(Held& out) {
    inv::PlayerInventory items;
    if (!inv::ReadAll(items)) return false;
    out = CountIn(items, g_key);
    return true;
}

// The equipment slot the pack of the key is worn in, -1 for none.
int WornSlot() {
    inv::PlayerInventory items;
    if (!inv::ReadAll(items)) return -1;
    for (size_t i = 0; i < items.equipment.size(); ++i)
        if (items.equipment[i].data.className == DP::kPackClass && items.equipment[i].data.key == g_key)
            return static_cast<int>(i);
    return -1;
}

int EmptySlots() {
    inv::PlayerInventory items;
    if (!inv::ReadAll(items)) return -1;
    int n = 0;
    for (const auto& e : items.equipment)
        if (e.data.className.empty()) ++n;
    return n;
}

uint64_t RefusalsSaid() {
    const coop::hint_feed::Totals t = coop::hint_feed::Read();
    const coop::hint_feed::KindTally& k = t.byKind[static_cast<size_t>(coop::hint_feed::Kind::Refusal)];
    return k.popup + k.chat + k.hidden + k.silenced;
}

// Whether this peer's copy of the pack stands with its whole fill.
bool Filled(void* pack) {
    SR::SaveRecord record;
    return SR::CaptureRecord(pack, record) && ci::AttachNested(record) == ci::NestRead::Whole && WholeRecord(record);
}

// The copy of the pack to use: the key's actor, shared, its contents arrived and at rest.
void* FindPack() {
    void* found = nullptr;
    DP::ForEachPack([&](void* obj) {
        const uint32_t eid = DP::EidOf(obj);
        if (found || !eid || ue_wrap::prop::GetKeyString(obj) != g_key || coop::props::container_birth::IsBirthSlice(eid) ||
            coop::prop_drive_stream::IsParked(obj) || !Filled(obj))
            return;
        found = obj;
    });
    return found;
}

void Report(const Out& o) {
    Say("%s %d %c %d %d %d %d %d", g_round == 1 ? "out" : "out2", Slot(), o.code, o.reason, o.count, o.fill, o.alive,
        o.line);
}

void ReportUse(char code, int reason = 0, int line = 0) {
    Held held;
    Own(held);
    Out o;
    o.code = code;
    o.reason = reason;
    o.count = held.Total();
    o.fill = held.whole ? 1 : 0;
    o.alive = g_mirror.Get() ? 1 : 0;
    o.line = line;
    Report(o);
}

void LifeDone(const char* what) {
    UE_LOGI("[PACK-DRILL] CLIENT LIFE DONE: %s", what);
    PEER::LeaveForRejoin("pack drill: life 1 leaves for the rejoin");
    g_step = Step::Done;
}

// The use itself, by the pack's own option, never by equip(). A pack in the host's hand is used with the run key down: the
// "equip" option answers "Cannot equip" by itself while this player's copy does not lie loose. The use after the host let go
// is that option, so it waits until the copy lies loose again.
void Press() {
    void* pack = g_mirror.Get();
    void* player = coop::players::Registry::Get().Local();
    if (!pack) {
        if (ArmNow() != Arm::Race) { Invalid("the copy of the pack ended before its use"); return; }
        ReportUse('e');
        g_step = Step::Done;
        return;
    }
    g_refusals = RefusalsSaid();
    g_logFrom = PEER::LogSize();
    WEAR::ClearNoSpace();
    const char* why = "the pack's option did not run";
    const bool inHand = ArmNow() == Arm::Refused && g_round == 1;
    if (!(inHand ? DP::PressWithRun(player, pack, why) : DP::PressOption(player, pack, DP::kOptionEquip))) {
        Invalid(why);
        return;
    }
    const bool asked = CAR::dev::PendingId() != 0;
    if (ArmNow() == Arm::Full) {
        Held held;
        Own(held);
        Say("full %d %d %d %d", WEAR::SawNoSpace() ? 1 : 0, asked ? 1 : 0, g_mirror.Get() ? 1 : 0, held.worn);
        WEAR::UnwatchNoSpace();
        g_step = Step::Done;
        return;
    }
    if (asked) { Next(Step::Reply); return; }
    Held held;
    Own(held);
    if (held.Total() == 0 && g_mirror.Get()) {
        Invalid("the use opened no ask and put no pack into this player's lists");
        return;
    }
    ReportUse(held.Total() > 0 ? 'n' : 'e');
    g_step = Step::Done;
}

// The reply closes the ask; a grant of wear, race and putdown is then waited out until the pack is filed.
void StepReply() {
    if (CAR::dev::PendingId() != 0) { Waiting(kStepBoundMs, "the host never answered the use"); return; }
    const int reason = CAR::dev::LastRefusal();
    const Arm arm = ArmNow();
    if (reason != 0) {
        const bool refusedArm = arm == Arm::Refused;
        const bool gone = reason == static_cast<int>(coop::net::ContainerActReason::Gone);
        ReportUse(refusedArm || !gone ? 'r' : 'g', reason, RefusalsSaid() > g_refusals ? 1 : 0);
        if (refusedArm && g_round == 1) Next(Step::Again);   // the host lets go of the pack, then asks for a second use
        else g_step = Step::Done;
        return;
    }
    if (arm == Arm::Refused && g_round == 1) { ReportUse('a'); g_step = Step::Done; return; }
    if (arm == Arm::Kept || arm == Arm::Held) {
        ReportUse('a');
        Next(arm == Arm::Kept ? Step::Covered : Step::HeldWait);
        return;
    }
    Next(Step::Filed);
}

void StepFiled() {
    Held held;
    if (!Own(held) || held.Total() == 0 || WorldCount(g_key) != 0) {
        Waiting(kStepBoundMs, "granted, but the pack never stood in this player's lists with its copy ended");
        return;
    }
    ReportUse(held.worn ? 'w' : 'l');
    const Arm arm = ArmNow();
    if (arm == Arm::Wear) Next(Step::Covered);
    else if (arm == Arm::PutDown) Next(g_round == 1 ? Step::Drop : Step::Fill);
    else g_step = Step::Done;
}

void StepSettle() {
    if (!PEER::ClientSettled() || !(SecondLife() || coop::player_inventory_sync::ProfileReported())) {
        Waiting(kSettleBoundMs, "this peer's world never settled or its profile was never reported");
        return;
    }
    if (SecondLife()) {
        Say("ready2 %d", Slot());
        Next(Step::Back);
        return;
    }
    Held held;
    if (!Own(held)) { Waiting(kSettleBoundMs, "this player's lists never read"); return; }
    if (held.packs != 0) { Invalid("this player carries a backpack before the drill's own"); return; }
    if (ArmNow() == Arm::Full) {
        for (const wchar_t* c : WEAR::kWearables) {
            if (EmptySlots() == 0) break;
            ue_wrap::begin_equipment::GiveFromClass(c);
        }
        if (EmptySlots() != 0) { Invalid("the wearables did not take every equipment slot"); return; }
    }
    Say("ready %d", Slot());
    Next(Step::Find);
}

void StepFind() {
    std::string rest;
    if (g_key.empty()) {
        if (!HeardRest("staged ", &rest)) { Waiting(kSettleBoundMs, "the host never staged the pack"); return; }
        g_key.assign(rest.begin(), rest.end());
    }
    void* pack = FindPack();
    if (!pack) { Waiting(kSettleBoundMs, "the copy of the pack never stood with its contents"); return; }
    g_mirror.Set(pack);
    g_walk.reset();
    Next(Step::Walk);
}

void StepWalk() {
    void* pack = g_mirror.Get();
    if (!pack) { Invalid("the copy of the pack ended during the walk"); return; }
    if (!g_walk) {
        ue_wrap::FVector at{};
        if (!E::TryGetActorLocation(pack, at)) { Invalid("the pack's place does not read"); return; }
        g_walk = DIR::StartBackgroundWalk(at, kWalkReachCm, kWalkDeadlineS, /*carry=*/false, pack);
    }
    const int state = g_walk->state.load();
    if (state == 0) { Waiting(kStepBoundMs, "the walk to the pack never ended"); return; }
    if (state != 1) { Invalid("the walk to the pack failed"); return; }
    if (ArmNow() == Arm::Full && !WEAR::WatchNoSpace()) { Waiting(kStepBoundMs, "the hint watch never went live"); return; }
    if (g_round == 2) {
        void* again = g_mirror.Get();
        if (ArmNow() == Arm::Refused && again && !ue_wrap::engine::IsActorRootSimulatingPhysics(again)) {
            Waiting(kStepBoundMs, "the pack the host let go never lay loose on this player's side");
            return;
        }
        Press();
        return;
    }
    if (ArmNow() == Arm::Race && Slot() == 2) coop::net::fake_link_steps::WriteLagMs(kRaceLagMs);
    Say("at %d", Slot());
    Next(Step::Go);
}

void StepGo() {
    std::string rest;
    if (!HeardRest("go ", &rest)) { Waiting(kStepBoundMs, "the host never said go"); return; }
    if (::GetTickCount64() < std::strtoull(rest.c_str(), nullptr, 10)) return;
    Press();
}

void StepCovered() {
    if (!Heard("covered")) { Waiting(kStepBoundMs, "the host never said the hand-over was covered"); return; }
    if (ArmNow() != Arm::Kept) { LifeDone("the hand-over is covered"); return; }
    Held held;
    Own(held);
    Say("lists %d", held.Total());
    Next(Step::KeptDone);
}

// held: the feature's line says the profile it held has been answered; the first life has then done its work.
void StepHeldWait() {
    if (!PEER::LoggedSince(g_logFrom, kHeldAnswered)) {
        Waiting(kStepBoundMs, "the held profile was never answered");
        return;
    }
    Say("held %d", Slot());
    UE_LOGI("[PACK-DRILL] CLIENT LIFE DONE: the held profile is answered");
    Next(Step::HeldStored);
}

void StepDrop() {
    if (!Heard("drop")) { Waiting(kStepBoundMs, "the host never asked for the take-off"); return; }
    const int slot = WornSlot();
    bool removed = false;
    if (slot < 0 || !ue_wrap::begin_equipment::TakeOff(slot, /*drop=*/true, removed)) {
        Invalid("the pack could not be taken off with drop");
        return;
    }
    Say("down 1 %d", removed ? 1 : 0);
    Next(Step::Seen);
}

void StepSeen() {
    if (!Heard(g_round == 1 ? "seen 1" : "seen 2")) { Waiting(kStepBoundMs, "the host never saw the put-down pack"); return; }
    Held held;
    Own(held);
    Say("after %d %d %d", g_round, WorldCount(g_key), held.Total());
    if (g_round == 1) Next(Step::Again);
    else g_step = Step::Done;
}

void StepAgain() {
    if (!Heard("again")) { Waiting(kStepBoundMs, "the host never asked for the second use"); return; }
    g_round = 2;
    g_mirror.Reset();
    Next(Step::Find);
}

// The pockets filled, the pack taken off without drop: it goes into the list, or, as here, stays in the world.
void StepFill() {
    if (!Heard("fill")) { Waiting(kStepBoundMs, "the host never asked for the second take-off"); return; }
    const DP::FillStep step = DP::FillOwnList(g_fill, kBoxesPerTick, kMaxBoxes, "[PACK-DRILL] client:");
    if (step == DP::FillStep::Failed) { Invalid(g_fill.why); return; }
    if (step == DP::FillStep::More) return;
    const int slot = WornSlot();
    bool removed = false;
    if (slot < 0 || !ue_wrap::begin_equipment::TakeOff(slot, /*drop=*/false, removed)) {
        Invalid("the pack could not be taken off");
        return;
    }
    Say("down 2 %d", removed ? 1 : 0);
    Next(Step::Seen);
}

void StepBack() {
    std::string rest;
    if (!HeardRest("life2 ", &rest)) { Waiting(kStepBoundMs, "the host never named the pack"); return; }
    g_key.assign(rest.begin(), rest.end());
    Held held;
    if (!Own(held)) { Waiting(kStepBoundMs, "this player's lists never read"); return; }
    Say("back %d %d %d %d %d", held.worn, held.list, held.hand, held.whole ? 1 : 0, WorldCount(g_key));
    g_step = Step::Done;
}

}  // namespace

void ClientTick(coop::net::Session*) {
    if (Ended() || g_step == Step::Done) return;
    // The chat history records from the first read on: armed before the host's first line.
    if (g_step == Step::Settle) Heard("staged");
    if (!coop::players::Registry::Get().Local()) return;
    // The instant of the use and the fill run every tick; every other step reads a few times a second.
    if (g_step != Step::Go && g_step != Step::Fill) {
        const uint64_t now = ::GetTickCount64();
        if (now < g_nextMs) return;
        g_nextMs = now + kCheckEveryMs;
    }
    if (!g_stepMs) g_stepMs = ::GetTickCount64();
    switch (g_step) {
    case Step::Settle:     StepSettle(); return;
    case Step::Find:       StepFind(); return;
    case Step::Walk:       StepWalk(); return;
    case Step::Go:         StepGo(); return;
    case Step::Reply:      StepReply(); return;
    case Step::Filed:      StepFiled(); return;
    case Step::HeldWait:   StepHeldWait(); return;
    case Step::HeldStored:
        if (!Heard("stored")) return;   // the rig restarts this process after LIFE DONE whatever is said
        PEER::LeaveForRejoin("pack drill: life 1 leaves for the rejoin");
        g_step = Step::Done;
        return;
    case Step::Covered:    StepCovered(); return;
    case Step::KeptDone:
        if (Heard("done")) LifeDone("the kept pack is covered");
        else Waiting(kStepBoundMs, "the host never judged the kept pack");
        return;
    case Step::Drop:       StepDrop(); return;
    case Step::Seen:       StepSeen(); return;
    case Step::Again:      StepAgain(); return;
    case Step::Fill:       StepFill(); return;
    case Step::Back:       StepBack(); return;
    case Step::Done:       return;
    }
}

void ClientReset() {
    if (g_walk) DIR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    WEAR::UnwatchNoSpace();
    g_step = Step::Settle;
    g_stepMs = g_nextMs = 0;
    g_round = 1;
    g_key.clear();
    g_mirror.Reset();
    g_fill = DP::ListFill{};
}

}  // namespace coop::dev::pack_drill::detail
