// coop/dev/hostile_drill_bury_use.cpp -- see coop/dev/hostile_drill_bury_use.h.

#include "hostile_drill_bury_use.h"

#include "coop/dev/bury_drill_use.h"
#include "coop/dev/bury_mound_walk.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/hand_carry.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/world/bury/bury_hole_client.h"
#include "coop/world/bury/bury_hole_host.h"
#include "coop/world/bury/bury_use_client.h"

#include "harness/autotest/peer_signal.h"

#include "ue_wrap/actors/growing_plant.h"
#include "ue_wrap/actors/save_record.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/dirthole_hole.h"

#include <cmath>
#include <cstring>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::hostile_drill::bury_use {
namespace {

namespace N   = coop::net;
namespace E   = ue_wrap::engine;
namespace H   = ue_wrap::dirthole_hole;
namespace PS  = harness::autotest::peer_signal;
namespace BDU = coop::dev::bury_drill_use;
namespace MW  = coop::dev::bury_mound_walk;
namespace HC  = coop::hand_carry;
namespace BHC = coop::bury_hole_client;
namespace BUC = coop::bury_use_client;
namespace SR  = ue_wrap::save_record;
namespace GP  = ue_wrap::growing_plant;

constexpr uint64_t kBoundMs = 300000;        // a bound only says INCONCLUSIVE
constexpr uint64_t kLegSpacingMs = 450;      // between one answer and the next ask: under the host's answer budget (4 a second, burst 2)
constexpr uint64_t kStageEveryMs = 1000;    // the host tries to stage a hole at most this often
constexpr int kStageTries = 20;              // the tries per hole; past them the arm says INCONCLUSIVE
constexpr float kBesideCm = 300.f;           // a hole born this close to the client's mound is the near hole (the host's rings reach 250 cm)
constexpr float kFarHoleCm = 1000.f;         // a hole born this far from the client's mound is the far hole: past the judge's reach by a long way
constexpr uint32_t kNoHoleId = 0x00FFFFFFu;  // a hole id the host never gave (ids count up from 1)
constexpr uint32_t kNoBallEid = 0x00FFFFF0u; // a prop eid the host never gave
constexpr const wchar_t* kPlushPath = L"/Game/objects/prop_eriePlush.prop_eriePlush_C";
// Names a list_farmPlants row might carry, the first the client's table holds is the plant leg's.
constexpr const wchar_t* kPlantRows[] = {L"carrot", L"tomato", L"potato", L"onion", L"pepper", L"corn", L"wheat", L"cabbage"};

enum class Step { WaitReady, Stand, WaitHoles, Hand, Far, Dead, Class, Erie, Plant, FillDead, Done };

Step g_step = Step::WaitReady;
bool g_hooked = false, g_handTaken = false, g_asked = false, g_hostStaged[2] = {false, false}, g_plushLoaded = false;
bool g_hostBegun = false, g_hostStandRead = false, g_clientBegun = false, g_stood = false;
uint64_t g_stepMs = 0, g_answerMs = 0, g_stageMs = 0;
int g_stageTries = 0;
bool g_hostGaveUp = false;
uint32_t g_nearId = 0, g_farId = 0, g_expect = 0;
uint8_t g_expectReason = 0;
BDU::Stand g_hostStand;   // host: where the client stands, from its mark
MW::MoundWalk g_mounds;   // client: the director's walk up to a mound of the host's, whose ground the dig takes
SR::SaveRecord g_record;   // the brick's, as the lane captures it; each leg forges from it

// The family's verdict form (hostile_drill.cpp, Fail): FAIL and INCONCLUSIVE at WARN with a colon, PASS with " -- " at INFO.
void Done(const char* marker, const char* why) {
    if (std::strcmp(marker, "PASS") == 0) UE_LOGI("[HOSTILE-DRILL] bury_use PASS -- %s", why);
    else UE_LOGW("[HOSTILE-DRILL] bury_use %s: %s", marker, why);
    g_mounds.Reset();
    g_step = Step::Done;
}

void Go(Step s) {
    g_step = s;
    g_stepMs = N::NowMs();
    g_asked = false;
}

float Dist(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// The host's holes born here once this client has stood at its mound: the one beside the mound is the near hole, one far from it the far.
void OnBorn(uint32_t id, void* actor) {
    H::Hole h;
    if (!g_stood || !H::Read(actor, h)) return;
    const float d = Dist(h.at, g_mounds.At());
    if (d <= kBesideCm) {
        if (g_nearId == 0) g_nearId = id;
    } else if (d >= kFarHoleCm && g_farId == 0) {
        g_farId = id;
    }
}

// The host's answer to one of this client's forged asks: the leg it ends is judged at once.
void OnAnswer(uint32_t requestId, bool consumed, uint8_t reason) {
    if (g_step == Step::Done || g_expect == 0 || requestId != g_expect) return;
    if (consumed) return Done("FAIL", "the host ran the hole's verb and took the item for an ask that must be refused");
    if (reason != g_expectReason) {
        char why[160];
        std::snprintf(why, sizeof(why), "the host refused request %u for reason %u, the leg needs %u", requestId, static_cast<unsigned>(reason),
                      static_cast<unsigned>(g_expectReason));
        return Done("FAIL", why);
    }
    g_expect = 0;
    g_answerMs = N::NowMs();
    switch (g_step) {
    case Step::Far: return Go(Step::Dead);
    case Step::Dead: return Go(Step::Class);
    case Step::Class: return Go(Step::Erie);
    case Step::Erie: return Go(Step::Plant);
    case Step::Plant: return Go(Step::FillDead);
    case Step::FillDead:
        return Done("PASS", "a far hole, a dead hole id, a class that is not the hand's, an erie plush, a plant row and a dead ball were each refused "
                            "for their own reason");
    default: return;
    }
}

// The leg's forged ask: it carries the record the leg names, to the hole the leg names; the expected answer's request id is kept.
void Ask(uint32_t holeId, const SR::SaveRecord& rec, uint8_t reason) {
    g_asked = true;
    g_expectReason = reason;
    g_expect = BUC::SendUse(holeId, rec);
    if (g_expect == 0) Done("INCONCLUSIVE", "an ask was not sent");
}

}  // namespace

void TickHost(coop::net::Session& s) {
    if (g_hostGaveUp || !coop::bury_hole_host::WatchLive() || !s.IsSlotWorldReady(1)) return;
    if (!g_hostBegun) {   // the client's mark is read through the rig's signal folder
        g_hostBegun = true;
        if (!PS::Begin("hostile-drill")) {
            g_hostGaveUp = true;
            return Done("INCONCLUSIVE", "VOTVCOOP_CAN_DIR is unset: the host cannot read where the client stands");
        }
    }
    // The client's legs begin when the host's holes are told it, so the host stages them only once what its judge reads is in place: the
    // erie plush's class (a fresh world holds none, so it is loaded here) and the farm table (which reads once the world is up).
    if (!g_plushLoaded) {
        g_plushLoaded = ue_wrap::asset_load::LoadObjectByPath(kPlushPath) != nullptr;
        return;
    }
    if (!ue_wrap::object_index::ClassByName(L"prop_eriePlush_C") || !GP::FarmRowsReadable()) return;
    if (g_hostStaged[0] && g_hostStaged[1]) return;
    if (!g_hostStandRead) {   // the holes are dug once the client has stood up to a mound: beside it, and beside another far from it
        g_hostStandRead = BDU::ReadStand(g_hostStand);
        return;
    }
    const uint64_t now = N::NowMs();
    if (now - g_stageMs < kStageEveryMs) return;   // a failed stage is up to 96 line traces: at most one try a second
    g_stageMs = now;
    if (++g_stageTries > kStageTries) {
        g_hostGaveUp = true;
        return Done("INCONCLUSIVE", "the host found no ground its dig takes beside the client's mound and a far one within its tries");
    }
    if (!g_hostStaged[0]) {
        g_hostStaged[0] = BDU::StageNear(g_hostStand) != nullptr;
        if (g_hostStaged[0]) g_stageTries = 0;   // the bound is per hole
    } else {
        g_hostStaged[1] = BDU::StageFar(g_hostStand);
    }
}

void TickClient(coop::net::Session*) {
    if (g_step == Step::Done) return;
    if (!g_hooked) {
        g_hooked = true;
        BHC::SetBornHook(&OnBorn);
        BUC::SetAnswerHook(&OnAnswer);
    }
    if (!g_clientBegun) {   // the mark of where this client stands is left through the rig's signal folder
        g_clientBegun = true;
        if (!PS::Begin("hostile-drill")) return Done("INCONCLUSIVE", "VOTVCOOP_CAN_DIR is unset: the client cannot tell the host where it stands");
    }
    void* const me = coop::players::Registry::Get().Local();
    const uint64_t now = N::NowMs();
    if (g_step == Step::WaitReady) {
        if (!me || !BHC::DrainApplied() || !coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        switch (g_mounds.Begin(me, nullptr, "hostile bury_use")) {
        case MW::Start::Walking: return Go(Step::Stand);
        case MW::Start::Unread: return Done("INCONCLUSIVE", "the client's mound list does not read, so no stand on ground the dig takes");
        case MW::Start::NoMound: return Done("INCONCLUSIVE", "the client holds no mound of the host's to stand beside");
        }
        return;
    }
    if (now - g_stepMs > kBoundMs) return Done("INCONCLUSIVE", "a step ended on no answer within its bound");
    if (!me) return;
    switch (g_step) {
    case Step::Stand: {
        switch (g_mounds.Tick()) {
        case MW::State::Walking: return;
        case MW::State::Moved: return Go(Step::Stand);
        case MW::State::Exhausted: return Done("INCONCLUSIVE", "the director's walk to each mound it tried failed or ran out of its deadline");
        case MW::State::Arrived: break;
        }
        BDU::Stand st;
        st.mound = g_mounds.At();
        if (!E::TryGetActorLocation(me, st.player)) return Done("INCONCLUSIVE", "the client's own place does not read at the mound");
        BDU::MarkStand(st);
        g_stood = true;
        UE_LOGI("[HOSTILE-DRILL] bury_use the client stands beside mound id %u; the host is told to dig a near hole beside it and a far one", g_mounds.Id());
        return Go(Step::WaitHoles);
    }
    case Step::WaitHoles:
        if (g_nearId == 0 || g_farId == 0) return;   // both holes are not told yet
        UE_LOGI("[HOSTILE-DRILL] bury_use the near hole is %u and the far hole %u", g_nearId, g_farId);
        return Go(Step::Hand);
    case Step::Hand: {
        if (!g_handTaken) {
            g_handTaken = true;
            if (!coop::dev::drill_hand::TakeIntoHandNow(L"brick", L"prop_C")) Done("INCONCLUSIVE", "a brick did not come into the hand");
            return;
        }
        void* const held = HC::LocalHeld();
        if (!coop::hand_item::OwnAnnounced(L"prop_C") || !held) return;   // the hold goes to the host ahead of the ask
        std::optional<HC::Capture> cap = HC::CaptureHeld(held);
        if (!cap) return Done("INCONCLUSIVE", "the held brick has no record the lane would send");
        g_record = cap->record;
        return Go(Step::Far);
    }
    default: break;
    }
    // A leg's ask goes when the last answer is spaced: the host answers a few a second.
    if (g_asked || now - g_answerMs < kLegSpacingMs) return;
    SR::SaveRecord rec = g_record;
    switch (g_step) {
    case Step::Far: return Ask(g_farId, rec, N::bury_reason::kFar);
    case Step::Dead: return Ask(kNoHoleId, rec, N::bury_reason::kDead);
    case Step::Class:
        rec.className = L"prop_shovel_C";   // the hand holds the brick
        return Ask(g_nearId, rec, N::bury_reason::kHand);
    case Step::Erie:
        rec.className = L"prop_eriePlush_C";
        return Ask(g_nearId, rec, N::bury_reason::kErie);
    case Step::Plant: {
        if (!GP::FarmRowsReadable()) return;   // the table reads once the world is up
        const wchar_t* row = nullptr;
        for (const wchar_t* candidate : kPlantRows)
            if (!row && GP::IsFarmRow(candidate)) row = candidate;
        if (!row) return Done("INCONCLUSIVE", "none of the candidate names is a list_farmPlants row on this client");
        if (rec.names.empty() || rec.names[0].empty()) return Done("INCONCLUSIVE", "the brick's record carries no name to forge");
        rec.names[0][0] = row;
        return Ask(g_nearId, rec, N::bury_reason::kPlant);
    }
    case Step::FillDead:
        g_asked = true;
        g_expectReason = N::bury_reason::kDead;
        g_expect = BUC::SendFill(g_nearId, kNoBallEid);
        if (g_expect == 0) Done("INCONCLUSIVE", "the fill was not sent");
        return;
    default: return;
    }
}

void OnDisconnect() {
    g_mounds.Reset();
    g_step = Step::WaitReady;
    g_hooked = g_handTaken = g_asked = g_plushLoaded = false;
    g_hostBegun = g_hostStandRead = g_clientBegun = g_stood = false;
    g_hostStaged[0] = g_hostStaged[1] = false;
    g_stepMs = g_answerMs = g_stageMs = 0;
    g_stageTries = 0;
    g_hostGaveUp = false;
    g_nearId = g_farId = g_expect = 0;
    g_expectReason = 0;
    g_hostStand = BDU::Stand{};
    g_record = SR::SaveRecord{};
}

}  // namespace coop::dev::hostile_drill::bury_use
