// coop/dev/pack_drill.cpp -- the drill's entry, what its halves share and the HOST's half, which judges; see
// coop/dev/pack_drill.h.

#include "coop/dev/pack_drill.h"

#include "pack_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/container_fixture.h"
#include "coop/dev/container_route_census.h"
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/drill_packs.h"
#include "coop/dev/drill_peer.h"
#include "coop/items/inventory_wire.h"
#include "coop/items/player_profile.h"
#include "coop/items/player_profile_stream.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/player_profile_store.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_drive.h"
#include "coop/player/remote_player.h"
#include "coop/props/container_birth.h"
#include "coop/props/prop_hold.h"
#include "coop/session/player_handshake.h"

#include "ue_wrap/actors/container_inventory.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace coop::dev::pack_drill {
namespace detail {
namespace {

namespace E   = ue_wrap::engine;
namespace R   = ue_wrap::reflection;
namespace ci  = ue_wrap::container_inventory;
namespace inv = ue_wrap::inventory;
namespace SR  = ue_wrap::save_record;
namespace CF  = coop::dev::container_fixture;
namespace DC  = coop::dev::drill_chat;
namespace DIR = coop::director;
namespace DP  = coop::dev::drill_packs;
namespace PEER = coop::dev::drill_peer;
namespace IW  = coop::inventory_wire;
namespace PP  = coop::player_profile;
namespace PS  = coop::player_profile_store;
namespace PST = coop::player_profile_stream;
namespace RV  = coop::rig_verdict;

constexpr const char* kTag = "pack";
constexpr const char* kHead = "PACK-DRILL ";
constexpr int kGuest = 1;          // the slot the pack is staged before, and whose stored profile is read
constexpr int kSecondGuest = 2;    // race
constexpr uint64_t kGoLeadMs = 500;
constexpr uint64_t kRaceLeadMs = 2000;   // the go line reaches both guests before the instant it names
constexpr float kPackAheadCm = 100.f;    // the pack's place before the guest's puppet
constexpr float kHandStandCm = 90.f;     // refused: the host stands this far past the pack, so it lies between the two
constexpr float kHandReachCm = 40.f;     // how near that stand its walk ends; the use key's trace is 200 long
constexpr int kHandWalkS = 60;
constexpr const char* kNewsSent = "pack_handover: news sent";

bool g_ended = false;

enum class Step : uint8_t {
    Ready, Stand, Fill, HandWalk, HandGrab, At, Out, LetGo, Covered, Lists, HeldSent, Down, World, After, Out2, BackReady,
    Report, Done
};
Step     g_step = Step::Ready;
uint64_t g_stepMs = 0;
uint64_t g_nextMs = 0;
int      g_round = 1;   // putdown: which of the two take-offs
ue_wrap::CachedObjRef g_pack;
ue_wrap::CachedObjRef g_box;
std::wstring g_key;
std::string g_signature;   // the pack's contents at the stage, slot by slot
ue_wrap::FVector g_stand{};   // refused: where the host grabs the pack from
std::shared_ptr<DIR::BackgroundWalk> g_walk;
std::unique_ptr<DIR::AimedGrab> g_grab;
uint64_t g_logFrom = 0;    // this peer's log as the pack was said staged

void Next(Step s) { g_step = s; g_stepMs = ::GetTickCount64(); }
bool Expired(uint64_t bound) {
    if (!g_stepMs) g_stepMs = ::GetTickCount64();
    return ::GetTickCount64() - g_stepMs > bound;
}
void Waiting(uint64_t bound, const char* what) {
    if (Expired(bound)) Verdict(RV::Outcome::Invalid, "host: %s", what);
}

std::string Narrow(const std::wstring& w) {
    std::string out;
    for (const wchar_t c : w) out.push_back(static_cast<char>(c));   // a key or a class name is ASCII
    return out;
}

// The contents slot by slot, containers inside containers read too.
std::wstring DeepTree(const std::vector<SR::SaveRecord>& recs, int depth) {
    std::wstring out;
    for (const auto& r : recs) {
        out += r.className;
        int32_t index = -1, length = -1;
        if (depth < 6 && ci::ContainerStackIndex(r, index)) {
            std::vector<SR::SaveRecord> inner;
            out += ci::ReadStack(index, inner, 512, length) ? L"{" + DeepTree(inner, depth + 1) + L"}" : L"{unread}";
        }
        out += L";";
    }
    return out;
}

std::string Signature(void* pack) {
    std::vector<SR::SaveRecord> recs;
    void* in = ci::InventoryOf(pack);
    if (!in || !ci::ReadContents(in, recs, 512)) return std::string("unread");
    return Narrow(DeepTree(recs, 0));
}

// The guest's stored profile, what it holds of the pack; false, the verdict said, when it does not read.
bool Stored(Held& out) {
    const std::string& guid = coop::player_handshake::GuidForSlot(kGuest);
    std::vector<uint8_t> blob;
    PP::Profile profile;
    if (guid.empty() || PS::Get(guid, blob) != PS::Found::Yes || !IW::Deserialize(blob, profile)) {
        Verdict(RV::Outcome::Invalid, "host: the guest's stored profile does not read");
        return false;
    }
    out = CountIn(profile.items, g_key);
    UE_LOGI("[PACK-DRILL] host: the stored profile holds the key worn=%d list=%d hand=%d whole=%d, packs of any key %d",
            out.worn, out.list, out.hand, out.whole ? 1 : 0, out.packs);
    return true;
}

int HostHeld() {
    inv::PlayerInventory own;
    return inv::ReadAll(own) ? CountIn(own, g_key).Total() : 0;
}

bool ReadOut(const char* head, Out& out) {
    std::string rest;
    if (!HeardRest(head, &rest)) return false;
    if (std::sscanf(rest.c_str(), "%c %d %d %d %d %d", &out.code, &out.reason, &out.count, &out.fill, &out.alive,
                    &out.line) != 6)
        return false;
    UE_LOGI("[PACK-DRILL] host: %s-> %c reason=%d count=%d fill=%d alive=%d line=%d", head, out.code, out.reason,
            out.count, out.fill, out.alive, out.line);
    return true;
}

// ---- the stage ------------------------------------------------------------------------------------------------

void StepReady(coop::net::Session* s) {
    const bool both = ArmNow() != Arm::Race || (Heard("ready 2") && s->IsSlotWorldReady(kSecondGuest));
    if (!Heard("ready 1") || !s->IsSlotWorldReady(kGuest) || !both) {
        Waiting(kSettleBoundMs, "the guests never said they were ready");
        return;
    }
    Next(Step::Stand);
}

void StepStand() {
    void* puppet = coop::puppet_drive::Puppet(kGuest).GetActor();   // spawned once the guest's pose arrives
    ue_wrap::FVector at{};
    if (!puppet || !R::IsLive(puppet) || !E::TryGetActorLocation(puppet, at)) {
        Waiting(kStepBoundMs, "the guest's puppet never stood");
        return;
    }
    const ue_wrap::FVector fwd = E::GetActorForwardVector(puppet);
    void* pack = nullptr;
    if (CF::Spawn(DP::kPackPath, DP::SpotBefore(at, fwd, kPackAheadCm, 0.f, 30.f), pack) != CF::Spawned::Ok) {
        Verdict(RV::Outcome::Invalid, "host: the backpack did not spawn as a container");
        return;
    }
    g_pack.Set(pack);
    g_stand = DP::SpotBefore(at, fwd, kPackAheadCm + kHandStandCm, 0.f, 0.f);
    void* box = nullptr;
    if (CF::Spawn(DP::kBoxPath, DP::SpotBefore(at, fwd, 170.f, -60.f, 30.f), box) != CF::Spawned::Ok) {
        Verdict(RV::Outcome::Invalid, "host: a gem box did not spawn as a container");
        return;
    }
    g_box.Set(box);
    Next(Step::Fill);
}

bool PutIn(void* container, void* item, const char* what) {
    bool took = false;
    {
        coop::dev::container_route_census::Quiet quiet;   // a fixture's fill is no route the census counts
        took = CF::AddObject(container, item);
    }
    if (!took) {
        Verdict(RV::Outcome::Invalid, "host: %s", what);
        return false;
    }
    E::DestroyActor(item);
    return true;
}

// The guests are told the pack's key: from here they may use it.
void SayStaged() {
    g_logFrom = PEER::LogSize();
    Say("staged %s", Narrow(g_key).c_str());
    Next(Step::At);
}

void StepFill() {
    void* pack = g_pack.Get();
    void* box = g_box.Get();
    if (!pack) { Verdict(RV::Outcome::Invalid, "host: the backpack died before it was filled"); return; }
    if (!box) { Verdict(RV::Outcome::Invalid, "host: a gem box died before it was filled"); return; }
    if (!CF::SlotBound(pack) || !CF::SlotBound(box)) {
        Waiting(kStepBoundMs, "a container never bound its contents slot");
        return;
    }
    void* drive = R::FindClass(DP::kDriveClass);
    void* disc = ue_wrap::asset_load::LoadObjectByPath(DP::kDiscPath);
    if (CF::Fill(box, disc, 3) != 3 || CF::Fill(pack, drive, 1) != 1) {
        Verdict(RV::Outcome::Invalid, "host: a container did not take its discs or its drive");
        return;
    }
    if (!PutIn(pack, box, "the backpack did not take the gem box")) return;
    SR::SaveRecord record;
    if (!SR::CaptureRecord(pack, record) || ci::AttachNested(record) != ci::NestRead::Whole || !WholeRecord(record)) {
        Verdict(RV::Outcome::Invalid, "host: the staged backpack does not read as this arm needs it");
        return;
    }
    g_key = ue_wrap::prop::GetKeyString(pack);
    g_signature = Signature(pack);
    if (g_key.empty() || g_key == L"None") { Verdict(RV::Outcome::Invalid, "host: the staged backpack has no key"); return; }
    UE_LOGI("[PACK-DRILL] host: staged a backpack eid=%u key=%ls holding %s", DP::EidOf(pack), g_key.c_str(),
            g_signature.c_str());
    if (ArmNow() == Arm::Refused) Next(Step::HandWalk);
    else SayStaged();
}

// ---- refused: the pack in the host's own grab -----------------------------------------------------------------

void StepHandWalk() {
    void* pack = g_pack.Get();
    if (!pack) { Verdict(RV::Outcome::Invalid, "host: the backpack died before the host grabbed it"); return; }
    if (!g_walk) g_walk = DIR::StartBackgroundWalk(g_stand, kHandReachCm, kHandWalkS, /*carry=*/false, pack);
    const int state = g_walk->state.load();
    if (state == 0) { Waiting(kStepBoundMs, "the host's walk to the pack never ended"); return; }
    void* player = coop::players::Registry::Get().Local();
    if (state != 1 || !player) { Verdict(RV::Outcome::Invalid, "host: the walk to the pack failed"); return; }
    g_walk.reset();
    g_grab = std::make_unique<DIR::AimedGrab>(player, pack);
    Next(Step::HandGrab);
}

void StepHandGrab() {
    const DIR::GrabState state = g_grab->Tick();
    if (state == DIR::GrabState::Failed) {
        Verdict(RV::Outcome::Invalid, "host: the grab did not take the pack: %s", g_grab->Why());
        return;
    }
    if (state == DIR::GrabState::Working || !coop::prop_hold::HostHolds(g_pack.Get())) {
        Waiting(kStepBoundMs, "the host's grab of the pack was never read as a hold");
        return;
    }
    g_grab.reset();
    UE_LOGI("[PACK-DRILL] host: the pack is in the host's own grab");
    SayStaged();
}

void StepAt() {
    const bool both = ArmNow() != Arm::Race || Heard("at 2");
    if (!Heard("at 1") || !both) { Waiting(kSettleBoundMs, "the guests never stood at the pack"); return; }
    if (ArmNow() == Arm::Refused && !coop::prop_hold::HostHolds(g_pack.Get())) {
        Verdict(RV::Outcome::Invalid, "host: the host's grab of the pack was lost before the guest's use");
        return;
    }
    Say("go %llu", static_cast<unsigned long long>(::GetTickCount64() +
                                                   (ArmNow() == Arm::Race ? kRaceLeadMs : kGoLeadMs)));
    Next(Step::Out);
}

// ---- the judging ----------------------------------------------------------------------------------------------

void JudgeRace() {
    Out a, b;
    if (!ReadOut("out 1 ", a) || !ReadOut("out 2 ", b)) { Waiting(kStepBoundMs, "a guest never said its use's end"); return; }
    const int world = WorldCount(g_key);
    const int host = HostHeld();
    const int total = world + host + a.count + b.count;
    const auto wears = [](const Out& o) { return o.code == 'w' || o.code == 'l'; };
    const auto lost = [](const Out& o) { return o.code == 'g' || o.code == 'e'; };
    const bool one = (a.code == 'w' && lost(b)) || (b.code == 'w' && lost(a));
    Verdict(total == 1 && one ? RV::Outcome::Pass : RV::Outcome::Fail,
            "packs of the key: %d (world %d, host %d, guest 1 %d, guest 2 %d); guest 1 %c reason %d, guest 2 %c reason %d "
            "(%d worn or listed)",
            total, world, host, a.count, b.count, a.code, a.reason, b.code, b.reason,
            (wears(a) ? 1 : 0) + (wears(b) ? 1 : 0));
}

void JudgeFull() {
    std::string rest;
    int hint = 0, asked = 0, alive = 0, worn = 0;
    if (!HeardRest("full ", &rest) || std::sscanf(rest.c_str(), "%d %d %d %d", &hint, &asked, &alive, &worn) != 4) {
        Waiting(kStepBoundMs, "the guest never said its use's end");
        return;
    }
    Held stored;
    if (!Stored(stored)) return;
    const bool stands = g_pack.Get() && WorldCount(g_key) == 1 && Signature(g_pack.Get()) == g_signature;
    const bool pass = hint == 1 && asked == 0 && alive == 1 && worn == 0 && stands && stored.packs == 0;
    Verdict(pass ? RV::Outcome::Pass : RV::Outcome::Fail,
            "the game's hint=%d, an ask=%d, the guest's copy stands=%d, worn=%d, the host's pack stands with its fill=%d, "
            "packs stored=%d",
            hint, asked, alive, worn, stands ? 1 : 0, stored.packs);
}

// A use of the pack while the host holds it: refused as not now, nothing changed. The host then lets go.
void JudgeRefused(const Out& o) {
    Held stored;
    if (!Stored(stored)) return;
    // Other causes answer not now too, so the host's own line has to name the grab.
    const bool reason = o.reason == static_cast<int>(coop::net::ContainerActReason::NotNow) &&
                        PEER::LoggedSince(g_logFrom, "held by the host's own grab");
    const bool news = PEER::LoggedSince(g_logFrom, kNewsSent);
    void* pack = g_pack.Get();
    const bool held = pack && coop::prop_hold::HostHolds(pack) && WorldCount(g_key) == 1 && Signature(pack) == g_signature;
    if (o.code != 'r' || !reason || o.line != 1 || o.alive != 1 || news || !held || stored.packs != 0) {
        Verdict(RV::Outcome::Fail,
                "the use of the held pack: %c reason %d for the grab=%d, a refusal line=%d, the guest's copy stands=%d, news sent=%d; the "
                "pack in the host's hand with its fill=%d, packs stored=%d",
                o.code, o.reason, reason ? 1 : 0, o.line, o.alive, news ? 1 : 0, held ? 1 : 0, stored.packs);
        return;
    }
    UE_LOGI("[PACK-DRILL] host: the held pack was refused as not now and nothing changed; the host lets go");
    void* player = coop::players::Registry::Get().Local();
    if (!player || !DIR::CallOnPlayer(player, L"dropGrabObject")) {
        Verdict(RV::Outcome::Invalid, "host: the grab could not be let go");
        return;
    }
    Next(Step::LetGo);
}

void StepLetGo() {
    void* pack = g_pack.Get();
    if (!pack) { Verdict(RV::Outcome::Invalid, "host: the backpack died as it was let go"); return; }
    const bool hand = coop::prop_hold::HostHolds(pack);
    const coop::prop_hold::Holder holder = coop::prop_hold::WhoHolds(pack, kGuest);
    if (hand || holder != coop::prop_hold::Holder::None) {
        if (Expired(kStepBoundMs))
            Verdict(RV::Outcome::Invalid, "host: after the let-go the pack is still held: in the hand=%d, '%s'",
                    hand ? 1 : 0, coop::prop_hold::HolderWhy(holder));
        return;
    }
    UE_LOGI("[PACK-DRILL] host: let go, nobody holds the pack");
    Say("again");
    Next(Step::Out2);
}

// The grant as the host sees it at once: its actor ended.
bool PackGone() {
    if (g_pack.Get() || WorldCount(g_key) != 0) {
        Verdict(RV::Outcome::Fail, "the pack still stands in the host's world after the grant (%d of its key)",
                WorldCount(g_key));
        return false;
    }
    return true;
}

void StepOut() {
    const Arm arm = ArmNow();
    if (arm == Arm::Race) { JudgeRace(); return; }
    if (arm == Arm::Full) { JudgeFull(); return; }
    Out o;
    if (!ReadOut("out 1 ", o)) { Waiting(kStepBoundMs, "the guest never said its use's end"); return; }
    if (arm == Arm::Refused) { JudgeRefused(o); return; }
    const char want = arm == Arm::Held || arm == Arm::Kept ? 'a' : 'w';
    if (o.code != want) {
        Verdict(RV::Outcome::Fail, "the guest's use came to '%c' (reason %d, packs %d), not a grant and a worn pack",
                o.code, o.reason, o.count);
        return;
    }
    if (!PackGone()) return;
    if (arm == Arm::Held) { Next(Step::HeldSent); return; }   // the stored profile is judged once the held one has landed
    Held stored;
    if (!Stored(stored)) return;
    if (stored.Total() != 1 || !stored.whole) {
        Verdict(RV::Outcome::Fail, "after the grant the stored profile holds the key %d times, whole=%d", stored.Total(),
                stored.whole ? 1 : 0);
        return;
    }
    if (arm == Arm::PutDown) {
        if (o.fill != 1) { Verdict(RV::Outcome::Fail, "the guest wears the pack without its whole fill"); return; }
        Say("drop");
        Next(Step::Down);
        return;
    }
    if (arm == Arm::Wear && o.fill != 1) {
        Verdict(RV::Outcome::Fail, "the guest wears the pack without its whole fill");
        return;
    }
    Next(Step::Covered);
}

// wear and kept: a profile as new as the hand-over has been taken.
void StepCovered() {
    if (PST::Uncovered(kGuest)) { Waiting(kStepBoundMs, "no profile of the guest covered the hand-over"); return; }
    Held stored;
    if (!Stored(stored)) return;
    const bool kept = ArmNow() == Arm::Kept;
    if (stored.Total() != 1 || stored.packs != 1 || !stored.whole || (kept && stored.list != 1)) {
        Verdict(RV::Outcome::Fail,
                "the covering profile holds the key worn=%d list=%d hand=%d whole=%d, packs of any key %d", stored.worn,
                stored.list, stored.hand, stored.whole ? 1 : 0, stored.packs);
        return;
    }
    Say("covered");
    Next(kept ? Step::Lists : Step::BackReady);
}

void StepLists() {
    std::string rest;
    if (!HeardRest("lists ", &rest)) { Waiting(kStepBoundMs, "the guest never counted its lists"); return; }
    const int n = std::atoi(rest.c_str());
    if (n != 0) {
        Verdict(RV::Outcome::Fail, "a guest that kept the pack holds it %d time(s) in its own lists", n);
        return;
    }
    Say("done");
    Next(Step::BackReady);
}

void StepHeld() {
    if (!Heard("held 1")) { Waiting(kStepBoundMs, "the guest's held profile was never answered"); return; }
    Held stored;
    if (!Stored(stored)) return;
    if (stored.list != 1 || stored.Total() != 1 || !stored.whole) {
        Verdict(RV::Outcome::Fail,
                "the pack is gone from the stored profile after the held one (worn=%d list=%d hand=%d whole=%d)",
                stored.worn, stored.list, stored.hand, stored.whole ? 1 : 0);
        return;
    }
    Say("stored");
    Next(Step::BackReady);
}

// ---- putdown --------------------------------------------------------------------------------------------------

void StepDown() {
    std::string rest;
    if (!HeardRest(g_round == 1 ? "down 1 " : "down 2 ", &rest)) {
        Waiting(kStepBoundMs, "the guest never took the pack off");
        return;
    }
    UE_LOGI("[PACK-DRILL] host: take-off %d, the game's answer %s", g_round, rest.c_str());
    Next(Step::World);
}

// The put-down pack in the host's world, read once its contents are no longer awaited from the guest.
void StepWorld() {
    void* pack = WorldPack(g_key);
    if (!pack || coop::props::container_birth::Awaited(pack, 0)) {
        Waiting(kStepBoundMs, pack ? "the put-down pack's contents never arrived" : "the host never had the pack put down");
        return;
    }
    SR::SaveRecord record;
    const bool whole = SR::CaptureRecord(pack, record) && ci::AttachNested(record) == ci::NestRead::Whole &&
                       WholeRecord(record);
    const int world = WorldCount(g_key);
    if (!whole || world != 1) {
        Verdict(RV::Outcome::Fail, "take-off %d: the host has %d pack(s) of the key, the first holding %s", g_round, world,
                Signature(pack).c_str());
        return;
    }
    UE_LOGI("[PACK-DRILL] host: take-off %d: one pack of the key stands here with its whole fill", g_round);
    g_pack.Set(pack);
    Say("seen %d", g_round);
    Next(Step::After);
}

void StepAfter() {
    std::string rest;
    int mirrors = 0, lists = 0;
    if (!HeardRest(g_round == 1 ? "after 1 " : "after 2 ", &rest) ||
        std::sscanf(rest.c_str(), "%d %d", &mirrors, &lists) != 2) {
        Waiting(kStepBoundMs, "the guest never counted its packs");
        return;
    }
    const int world = WorldCount(g_key);
    const int host = HostHeld();
    if (world != 1 || host != 0 || mirrors != 1 || lists != 0) {
        Verdict(RV::Outcome::Fail, "take-off %d: host world %d and lists %d, guest world %d and lists %d", g_round, world,
                host, mirrors, lists);
        return;
    }
    if (g_round == 2) {
        Verdict(RV::Outcome::Pass, "both take-offs left one pack on both peers, the host's with its whole fill");
        return;
    }
    Say("again");
    Next(Step::Out2);
}

void StepOut2() {
    Out o;
    if (!ReadOut("out2 1 ", o)) { Waiting(kStepBoundMs, "the guest never said its second use's end"); return; }
    if (o.code != 'w' || o.fill != 1) {
        Verdict(RV::Outcome::Fail, "the second use came to '%c' (reason %d), worn with its fill=%d", o.code, o.reason, o.fill);
        return;
    }
    if (!PackGone()) return;
    if (ArmNow() == Arm::Refused) {
        Held stored;
        if (!Stored(stored)) return;
        const int host = HostHeld();
        const bool one = stored.packs == 1 && stored.Total() == 1 && stored.whole && o.count == 1 && host == 0;
        Verdict(one ? RV::Outcome::Pass : RV::Outcome::Fail,
                "refused in the host's hand, granted once let go: the key stored %d times, whole=%d, packs stored=%d, in "
                "the host's lists %d, in the guest's %d",
                stored.Total(), stored.whole ? 1 : 0, stored.packs, host, o.count);
        return;
    }
    g_round = 2;
    Say("fill");
    Next(Step::Down);
}

// ---- the second life ------------------------------------------------------------------------------------------

void StepBackReady() {
    if (!Heard("ready2 1")) { Waiting(kSettleBoundMs, "the guest never came back"); return; }
    Say("life2 %s", Narrow(g_key).c_str());
    Next(Step::Report);
}

void StepReport() {
    std::string rest;
    int worn = 0, list = 0, hand = 0, fill = 0, mirrors = 0;
    if (!HeardRest("back ", &rest) ||
        std::sscanf(rest.c_str(), "%d %d %d %d %d", &worn, &list, &hand, &fill, &mirrors) != 5) {
        Waiting(kStepBoundMs, "the rejoined guest never said what it holds");
        return;
    }
    Held stored;
    if (!Stored(stored)) return;
    const int world = WorldCount(g_key);
    const bool wear = ArmNow() == Arm::Wear;
    const bool held = wear ? worn == 1 && list == 0 : list == 1 && worn == 0;
    const bool one = !wear || (stored.packs == 1 && stored.Total() == 1 && stored.whole);
    const bool pass = held && hand == 0 && fill == 1 && mirrors == 0 && world == 0 && one;
    Verdict(pass ? RV::Outcome::Pass : RV::Outcome::Fail,
            "rejoined: worn=%d list=%d hand=%d whole=%d, packs in the world host %d guest %d, stored: key %d, packs %d", worn,
            list, hand, fill, world, mirrors, stored.Total(), stored.packs);
}

}  // namespace

// ---- what both halves share -----------------------------------------------------------------------------------

Arm ArmNow() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::pack_drill);
        if (v == "wear") return Arm::Wear;
        if (v == "held") return Arm::Held;
        if (v == "kept") return Arm::Kept;
        if (v == "race") return Arm::Race;
        if (v == "full") return Arm::Full;
        if (v == "refused") return Arm::Refused;
        if (v == "putdown") return Arm::PutDown;
        return Arm::Off;
    }();
    return arm;
}

const char* ArmName() {
    static const char* const names[] = {"off", "wear", "held", "kept", "race", "full", "refused", "putdown"};
    return names[static_cast<int>(ArmNow())];
}

bool SecondLife() {
    static const bool second = coop::config::ResolveEnum(::coop::config_registry::rows::pack_drill_life) == "2";
    return second;
}

void Say(const char* fmt, ...) {
    char line[160];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    UE_LOGI("[PACK-DRILL] says \"%s\"", line);
    DC::Say(std::string(kHead) + line);
}

bool Heard(const char* line) { return DC::SeenHas(std::string(kHead) + line); }

bool HeardRest(const char* head, std::string* rest) { return DC::SeenRestOf(std::string(kHead) + head, rest); }

void Verdict(RV::Outcome outcome, const char* fmt, ...) {
    if (g_ended) return;
    g_ended = true;
    char why[360];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);
    RV::Say(kTag, outcome, "%s: %s", ArmName(), why);
}

bool Ended() { return g_ended; }

bool WholeRecord(const SR::SaveRecord& r) {
    SR::SaveRecord pack = r;
    if (!pack.nestedCarried) ci::AttachNested(pack);
    if (!pack.nestedCarried || pack.nested.size() != 2) return false;
    bool drive = false, box = false;
    for (const SR::SaveRecord& c : pack.nested) {
        if (c.className == DP::kDriveClass) drive = true;
        if (c.className != DP::kBoxClass || !c.nestedCarried || c.nested.size() != 3) continue;
        box = true;
        for (const SR::SaveRecord& d : c.nested) box = box && d.className == DP::kDiscClass;
    }
    return drive && box;
}

Held CountIn(const inv::PlayerInventory& items, const std::wstring& key) {
    Held out;
    bool read = false;
    const auto take = [&](const SR::SaveRecord& r, int& where) {
        if (r.className != DP::kPackClass) return;
        ++out.packs;
        if (r.key != key) return;
        ++where;
        if (!read) out.whole = WholeRecord(r);
        read = true;
    };
    for (const auto& r : items.inventory) take(r, out.list);
    for (const auto& e : items.equipment) take(e.data, out.worn);
    for (const auto& e : items.hold) take(e.data, out.hand);
    return out;
}

int WorldCount(const std::wstring& key) {
    int n = 0;
    DP::ForEachPack([&](void* obj) {
        if (ue_wrap::prop::GetKeyString(obj) == key) ++n;
    });
    return n;
}

void* WorldPack(const std::wstring& key) {
    void* found = nullptr;
    DP::ForEachPack([&](void* obj) {
        if (!found && ue_wrap::prop::GetKeyString(obj) == key) found = obj;
    });
    return found;
}

void HostTick(coop::net::Session* s) {
    if (Ended() || g_step == Step::Done) return;
    const uint64_t now = ::GetTickCount64();
    if (g_step != Step::HandGrab) {   // the grab runs every tick; every other step reads a few times a second
        if (now < g_nextMs) return;
        g_nextMs = now + kCheckEveryMs;
    }
    switch (g_step) {
    case Step::Ready:     StepReady(s); return;
    case Step::Stand:     StepStand(); return;
    case Step::Fill:      StepFill(); return;
    case Step::HandWalk:  StepHandWalk(); return;
    case Step::HandGrab:  StepHandGrab(); return;
    case Step::At:        StepAt(); return;
    case Step::Out:       StepOut(); return;
    case Step::LetGo:     StepLetGo(); return;
    case Step::Covered:   StepCovered(); return;
    case Step::Lists:     StepLists(); return;
    case Step::HeldSent:  StepHeld(); return;
    case Step::Down:      StepDown(); return;
    case Step::World:     StepWorld(); return;
    case Step::After:     StepAfter(); return;
    case Step::Out2:      StepOut2(); return;
    case Step::BackReady: StepBackReady(); return;
    case Step::Report:    StepReport(); return;
    case Step::Done:      return;
    }
}

void HostReset() {
    if (g_step != Step::Ready && g_step != Step::Stand && g_step != Step::Fill) return;   // the fixture stands
    g_step = Step::Ready;
    g_stepMs = g_nextMs = 0;
    g_pack.Reset();
    g_box.Reset();
}

}  // namespace detail

void Tick(coop::net::Session* s) {
    if (detail::ArmNow() == Arm::Off || !s) return;
    if (s->role() == coop::net::Role::Host) detail::HostTick(s);
    else if (s->connected()) detail::ClientTick(s);
}

void OnDisconnect() {
    if (detail::ArmNow() == Arm::Off) return;
    detail::HostReset();
    detail::ClientReset();
}

}  // namespace coop::dev::pack_drill
