// coop/dev/bury_drill_dig.cpp -- see coop/dev/bury_drill_dig.h.

#include "coop/dev/bury_drill_dig.h"

#include "coop/dev/director/aim_fan.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/net_clock.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/bury/bury_client.h"
#include "coop/world/bury/bury_hole_client.h"
#include "coop/world/bury/bury_hole_host.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/dirthole_hole.h"
#include "ue_wrap/world/dirthole_item.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <unordered_map>

namespace coop::dev::bury_drill_dig {
namespace {

namespace RV = coop::rig_verdict;
namespace PS = harness::autotest::peer_signal;
namespace D  = ue_wrap::dirthole_item;
namespace H  = ue_wrap::dirthole_hole;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace DR = coop::director;
namespace sg = ue_wrap::script_gate;

constexpr const char* kTag = "bury-drill";
constexpr uint64_t kBoundMs = 300000;     // a bound only says INVALID
constexpr float kWalkReachCm = 70.f;      // the shovel's trace is 200 cm long from the camera, so the walker stands close
constexpr int kWalkDeadlineS = 300;
constexpr float kNearMoundCm = 150.f;     // a hole or a prop this close to the mound is the dig's
constexpr float kNearLootCm = 250.f;
constexpr size_t kCandidates = 5;

// The row of the hole's reveal, watched on a client for what it runs: a POST fires only for a body that ran, and the lane cancels every
// hole's BeginPlay on a client, so a POST is the red's local reveal.
UE_FACT_FN(kRowHoleBegin, "bury", L"dirthole_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagHolePost = 0x42524444;  // 'BRDD'


// ---- dig_reveal ----

enum class Step { WaitReady, Pick, Walk, Hand, Aim, Swing, Wait, Done };
struct Candidate {
    void* actor;
    uint32_t id;
    ue_wrap::FVector at;
    float dist;
};

Step g_step = Step::WaitReady;
bool g_drained = false, g_watched = false, g_swung = false;
uint64_t g_stepMs = 0;
std::unordered_map<void*, uint32_t> g_idOf;
std::vector<Candidate> g_cands;
size_t g_candAt = 0;
ue_wrap::CachedObjRef g_mound;
uint32_t g_id = 0;
ue_wrap::FVector g_at{};
std::shared_ptr<DR::BackgroundWalk> g_walk;
DR::AimFan g_fan;
bool g_bornOk = false, g_goneOk = false, g_lootOk = false;

void Say(RV::Outcome o, const char* text) {
    g_step = Step::Done;
    RV::Say(kTag, o, "dig_reveal: %s", text);
}

void Go(Step s) {
    g_step = s;
    g_stepMs = coop::net::NowMs();
}

void CancelWalk() {
    if (g_walk && g_walk->state.load() == 0) DR::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
}

void CheckAll() {
    if (g_bornOk && g_goneOk && g_lootOk && g_step != Step::Done)
        Say(RV::Outcome::Pass, "the client's dig made the host's hole beside the mound, ended the mound and brought the host's loot prop here");
}

// The hole of the host's that this client was told of, beside the mound it dug on.
void OnBorn(uint32_t, void* actor) {
    H::Hole h;
    if (!g_swung || g_step == Step::Done || !H::Read(actor, h)) return;
    const float dx = h.at.X - g_at.X, dy = h.at.Y - g_at.Y, dz = h.at.Z - g_at.Z;
    if (std::sqrt(dx * dx + dy * dy + dz * dz) > kNearMoundCm) return;
    g_bornOk = true;
    CheckAll();
}

// A prop copy of the host's bound beside the mound after the swing: the loot the reveal minted on the host.
void OnPropBound(uint32_t, void* actor) {
    ue_wrap::FVector at{};
    if (!g_swung || g_step == Step::Done || !actor || !E::TryGetActorLocation(actor, at)) return;
    const float dx = at.X - g_at.X, dy = at.Y - g_at.Y, dz = at.Z - g_at.Z;
    if (std::sqrt(dx * dx + dy * dy + dz * dz) > kNearLootCm) return;
    g_lootOk = true;
    CheckAll();
}

// A hole's BeginPlay ran on this client: the lane cancels every one, so this is a hole that revealed here (the red).
void OnHolePost(const sg::Call&) {
    if (g_step == Step::Done || g_step == Step::WaitReady) return;
    Say(RV::Outcome::Fail, "a hole's BeginPlay ran on the client: its reveal made a loot prop here that the host never sent");
}

bool Hooked() {
    static bool done = false;
    if (done) return true;
    done = true;
    coop::bury_hole_client::SetBornHook(&OnBorn);
    coop::bury_client::SetPropBoundHook(&OnPropBound);
    return true;
}

bool NextWalk() {
    while (g_candAt < g_cands.size()) {
        const Candidate& c = g_cands[g_candAt++];
        if (!R::IsLive(c.actor)) continue;
        g_mound.Set(c.actor);
        g_id = c.id;
        g_at = c.at;
        g_walk = DR::StartBackgroundWalk(c.at, kWalkReachCm, kWalkDeadlineS, false, c.actor);   // walked up to, never deleted
        Go(Step::Walk);
        UE_LOGI("bury-drill: dig_reveal: walking to mound id %u at %.0f %.0f %.0f (%.0f cm away)", c.id, static_cast<double>(c.at.X),
                static_cast<double>(c.at.Y), static_cast<double>(c.at.Z), static_cast<double>(c.dist));
        return true;
    }
    return false;
}

void Pick(void* me) {
    ue_wrap::FVector mine{};
    std::vector<void*> held;
    if (!E::TryGetActorLocation(me, mine) || !D::ReadHeld(held)) return Say(RV::Outcome::Invalid, "the client's mound list does not read");
    for (void* actor : held) {
        D::Mound m;
        const auto it = g_idOf.find(actor);
        if (it == g_idOf.end() || D::ReadPartial(actor, m) != D::ReadState::Whole || m.grab) continue;
        const float dx = m.at.X - mine.X, dy = m.at.Y - mine.Y;
        g_cands.push_back({actor, it->second, m.at, std::sqrt(dx * dx + dy * dy)});
    }
    std::sort(g_cands.begin(), g_cands.end(), [](const Candidate& a, const Candidate& b) { return a.dist < b.dist; });
    if (g_cands.size() > kCandidates) g_cands.resize(kCandidates);
    if (!NextWalk()) Say(RV::Outcome::Invalid, "the client holds no mound the host named, to dig on");
}

void Walk() {
    const int st = g_walk ? g_walk->state.load() : 2;
    if (st == 0) return;
    CancelWalk();
    if (st == 1) return Go(Step::Hand);
    if (!NextWalk()) Say(RV::Outcome::Invalid, "the director's walk to each mound it tried failed or ran out of its deadline");
}

void Aim(void* me) {
    void* const mound = g_mound.Get();
    if (!mound) return Say(RV::Outcome::Invalid, "the mound is gone before the swing");
    ue_wrap::FVector at = g_at;
    at.Z += 5.f;
    void* const hit = E::ReadMainPlayerHitActor(me);
    const auto st = g_fan.Tick(me, at, hit != nullptr && D::ClassIndexOf(hit) < 0);
    if (st == DR::AimFan::State::Failed) return Say(RV::Outcome::Invalid, "the camera was fanned round the mound and the player's trace never named the ground");
    if (st == DR::AimFan::State::Aimed) Go(Step::Swing);
}

// The shovel's own use, as the use key runs it.
void Swing(void* me) {
    if (!coop::hand_item::OwnAnnounced(L"prop_shovel_C")) return;   // the hold goes to the host ahead of the ask
    void* const hand = coop::hand_item::LocalHandActor();
    void* const fn = hand ? R::FindDispatchFunctionCached(R::ClassOf(hand), L"playerHandUse_RMB") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<void*>(L"player", me)) return Say(RV::Outcome::Invalid, "the shovel's playerHandUse_RMB did not resolve");
    g_swung = true;
    if (!ue_wrap::Call(hand, f)) return Say(RV::Outcome::Invalid, "the shovel's use was refused");
    UE_LOGI("bury-drill: dig_reveal: swung at mound id %u", g_id);
    Go(Step::Wait);
}

// ---- join, the holes' half ----

bool g_staged = false, g_stageFailSaid = false;
uint32_t g_expectCount = 0;
uint64_t g_expectDigest = 0;
bool g_expectSet = false;

}  // namespace

void OnClientDrainDone() { g_drained = true; }

void OnClientRow(uint32_t id, void* actor) { g_idOf[actor] = id; }

void OnClientGone(uint32_t id) {
    if (!g_swung || g_step == Step::Done || id != g_id) return;
    g_goneOk = true;
    CheckAll();
}

void TickClient(uint64_t now) {
    if (g_step == Step::Done) return;
    Hooked();
    if (!g_watched) g_watched = sg::WatchName(kRowHoleBegin, kTagHolePost, nullptr, &OnHolePost);
    void* const me = coop::players::Registry::Get().Local();
    if (g_step == Step::WaitReady) {
        if (!me || !g_drained || !coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        return Go(Step::Pick);
    }
    if (now - g_stepMs > kBoundMs) {
        CancelWalk();
        return Say(RV::Outcome::Invalid, "the dig's three effects did not all apply within the bound of the step");
    }
    if (!me) return;
    switch (g_step) {
    case Step::Pick: return Pick(me);
    case Step::Walk: return Walk();
    case Step::Hand:
        if (!coop::dev::drill_hand::TakeIntoHandNow(L"shovel", L"prop_shovel_C")) return Say(RV::Outcome::Invalid, "a shovel did not come into the hand");
        return Go(Step::Aim);
    case Step::Aim: return Aim(me);
    case Step::Swing: return Swing(me);
    default: return;
    }
}

void StageHostHole() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (g_staged || !me || !E::TryGetActorLocation(me, at)) return;
    H::Hole h;
    h.at = ue_wrap::FVector{at.X + 300.f, at.Y, at.Z - 80.f};
    g_staged = H::Spawn(h) != nullptr;
    if (!g_staged && g_stageFailSaid) return;
    if (!g_staged) g_stageFailSaid = true;
    UE_LOGI("bury-drill: join: the host %s a hole of its own before the client joins", g_staged ? "dug" : "could not dig");
}

bool HostHoleStaged() { return g_staged; }

void OnHostHoleDrain(int slot, const std::vector<uint32_t>& owed) {
    if (slot != 1) return;
    g_expectCount = 0;
    g_expectDigest = 0;
    for (const uint32_t id : owed) {
        H::Hole h;
        if (!coop::bury_hole_host::HoleOfId(id, h)) continue;   // it ended since
        const float place[3] = {h.at.X, h.at.Y, h.at.Z};
        g_expectDigest += coop::bury_hole_client::HoleHash(id, place);
        ++g_expectCount;
    }
    g_expectSet = true;
    UE_LOGI("bury-drill: join: the host's hole drain of slot 1 owes %u hole(s) (digest %llx)", g_expectCount,
            static_cast<unsigned long long>(g_expectDigest));
}

void OnClientHoleDrainDone(uint32_t) {
    uint32_t count = 0;
    uint64_t digest = 0;
    coop::bury_hole_client::DigestHeld(count, digest);
    char line[64];
    std::snprintf(line, sizeof(line), "%u %llx", count, static_cast<unsigned long long>(digest));
    PS::Mark(kHoleReport, line);
    UE_LOGI("bury-drill: join: the client reports its holes %s", line);
}

HoleVerdict JudgeHoles(const std::string& report, char* why, size_t cap) {
    char* stop = nullptr;
    const unsigned long count = std::strtoul(report.c_str(), &stop, 10);
    const unsigned long long digest = stop ? std::strtoull(stop, nullptr, 16) : 0;
    if (!g_expectSet || g_expectCount == 0) {
        std::snprintf(why, cap, "the host's hole drain owed no hole: the host's own hole did not stand at its start");
        return HoleVerdict::Invalid;
    }
    if (count != g_expectCount || digest != g_expectDigest) {
        std::snprintf(why, cap, "the joiner holds %lu hole(s), the host's drain owed %u (digests %s)", count, g_expectCount,
                      digest == g_expectDigest ? "equal" : "differ");
        return HoleVerdict::Fail;
    }
    std::snprintf(why, cap, "the joiner holds the %u hole(s) the host's drain owed it, by id and place", g_expectCount);
    return HoleVerdict::Pass;
}

void OnDisconnect() {
    CancelWalk();
    g_step = Step::WaitReady;
    g_drained = g_swung = false;
    g_stepMs = 0;
    g_idOf.clear();
    g_cands.clear();
    g_candAt = 0;
    g_mound.Reset();
    g_id = 0;
    g_bornOk = g_goneOk = g_lootOk = false;
    g_staged = false;
    g_expectCount = 0;
    g_expectDigest = 0;
    g_expectSet = false;
}

}  // namespace coop::dev::bury_drill_dig
