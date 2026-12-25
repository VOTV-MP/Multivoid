// coop/dev/pile_take_drill_guest.cpp -- the guest's side: placed by the game's teleport beside what the host names, it acts
// as its arm says and judges what only it can see, then reports to the host. See coop/dev/pile_take_drill.h.

#include "pile_take_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_peer.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/hand_give.h"
#include "coop/props/prop_act_port_dev.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_drive_stream.h"

#include "ue_wrap/actors/player_grab.h"
#include "ue_wrap/actors/trash_pile.h"
#include "ue_wrap/desk/analog_desk.h"
#include "ue_wrap/engine/engine.h"

#include <cstdio>
#include <string>

namespace coop::dev::pile_take_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace AD = ue_wrap::analog_desk;
namespace TP = ue_wrap::trash_pile;
namespace HG = coop::hand_give;
namespace RQ = coop::prop_act_request;
namespace KD = coop::prop_act_kit::dev;

constexpr uint64_t kSettleBoundMs = 180000;
constexpr uint64_t kWordBoundMs = 300000;   // the host's next word, which may wait for another guest
constexpr uint64_t kActBoundMs = 120000;
constexpr float kSpawnNearCm = 300.f;
constexpr int kKeptFrames = 60;

enum class Step { Ready, Pile, Landed, Act, Target, Take, AwayBrick, AwayGive, AwayKept, Vacuum, Last, Check, Done };

Step g_step = Step::Ready;
uint64_t g_since = 0;
uint32_t g_eid = 0, g_other = 0, g_bits = 0;
ue_wrap::FVector g_at{}, g_atOther{};
std::vector<uint32_t> g_spawns;   // vacuum: the host's births beside the two piles
KD::Seen g_seen0;
uint32_t g_gone0 = 0, g_give0 = 0, g_piece = 0, g_brick = 0, g_lagMs = 0;
Refusals g_refusals0;
uint64_t g_mark = 0;
int g_frame = 0;

void Go(Step step) {
    g_step = step;
    g_since = NowMs();
}

bool Overdue(uint64_t boundMs, const char* what) {
    if (NowMs() - g_since <= boundMs) return false;
    Verdict(Outcome::Invalid, "%s", what);
    return true;
}

// The host's word for the act has come; each arm's start.
void StartAct(void* me, const Msg& m) {
    switch (TheArm()) {
    case Arm::Hand:
    case Arm::Brick:
    case Arm::Plate:
        return Go(Step::Target);
    case Arm::Away:
        g_brick = m.args.empty() ? 0 : m.args[0];
        return Go(Step::AwayBrick);
    case Arm::Vacuum: {
        if (m.args.size() < 2) return Verdict(Outcome::Invalid, "the host's vacuum word is short");
        g_other = m.args[0];
        g_bits = m.args[1];
        g_lagMs = static_cast<uint32_t>(coop::config::ResolveInt(::coop::config_registry::rows::net_fakelag_ms));
        if (g_lagMs == 0) return Verdict(Outcome::Invalid, "the link is not slow: net.fakelag_ms is 0 on this guest");
        void* const second = LiveProp(g_other);
        if (!second || !E::TryGetActorLocation(second, g_atOther))
            return Verdict(Outcome::Invalid, "the second pile has no copy here");
        g_seen0 = KD::Read();
        g_spawns.clear();
        return Go(Step::Vacuum);
    }
    case Arm::Last: {
        void* const pile = LiveProp(g_eid);
        int a = 0, b = 0;
        if (!pile || !TP::ReadAmounts(pile, a, b) || a + b != 1)
            return Verdict(Outcome::Invalid, "the pile does not read one bit here (%d/%d)", a, b);
        g_seen0 = KD::Read();
        g_refusals0 = MarkRefusals();
        g_gone0 = RQ::dev::RefusedCount(coop::net::PropActReason::Gone);
        g_give0 = HG::dev::LastGiveEid();
        g_piece = 0;
        if (!CallPlayerGrabbed(pile, me)) return Verdict(Outcome::Invalid, "the press on the pile could not run");
        return Go(Step::Last);
    }
    default:
        return Verdict(Outcome::Invalid, "the host sent an act this arm does not have");
    }
}

// The hand-like arms wait for their target to stand here as the host's: a pile, a stack with bricks, the plate unbolted.
void TargetStep(void* me) {
    bool ready = false;
    if (TheArm() == Arm::Plate) {
        uint8_t bits = 0;
        void* const desk = AD::Find();
        ready = desk && AD::ReadPlates(desk, bits) && (bits & 1u) && (bits & 0x10u);
    } else if (void* const target = LiveProp(g_eid)) {
        int n = 1;
        ready = TheArm() != Arm::Brick || (ReadIntOf(target, L"bricks", n) && n > 0);
    }
    if (!ready) {
        Overdue(kActBoundMs, "the target of the take never stood here as the host's");
        return;
    }
    if (TakeStart(me, g_eid)) Go(Step::Take);
}

void AwayBrickStep(void* me) {
    void* const brick = LiveProp(g_brick);
    if (!brick || coop::prop_drive_stream::IsParked(brick) || !ue_wrap::player_grab::PickUpIntoHand(me, brick)) {
        Overdue(kActBoundMs, "the host's brick was not taken in hand");
        return;
    }
    void* const pile = LiveProp(g_eid);
    g_mark = coop::dev::drill_peer::LogSize();
    g_give0 = HG::dev::LastGiveEid();
    g_refusals0 = MarkRefusals();
    Say("the brick is in hand; a press on the pile");
    if (!pile || !CallPlayerGrabbed(pile, me)) return Verdict(Outcome::Invalid, "the press on the pile could not run");
    Go(Step::AwayGive);
}

void AwayGiveStep() {
    const uint32_t eid = HG::dev::LastGiveEid();
    char needle[48];
    std::snprintf(needle, sizeof(needle), "hand_give: eid=%u", eid);
    std::string line;
    if (const char* why = eid == g_give0 ? RefusedSince(g_refusals0) : nullptr)
        return Verdict(Outcome::Fail, "the host refused the take: %s", why);
    if (eid == g_give0 || !coop::dev::drill_peer::LineSince(g_mark, needle, line)) {
        Overdue(kActBoundMs, "no give was handled");
        return;
    }
    if (line.find("taken into the hand") != std::string::npos)
        return Verdict(Outcome::Fail, "the hand changed: the given piece was taken over the brick");
    if (line.find("the player holds something") == std::string::npos) {
        const size_t from = line.find("hand_give:");
        return Verdict(Outcome::Invalid, "the piece lay for another reason: %s",
                       line.c_str() + (from == std::string::npos ? 0 : from));
    }
    g_piece = eid;
    g_frame = 0;
    Go(Step::AwayKept);
}

void AwayKeptStep(coop::net::Session& s, void* me) {
    Hands h;
    void* const brick = LiveProp(g_brick);
    if (!ReadHands(me, h) || !brick || h.grab != brick) return Verdict(Outcome::Fail, "the hand changed");
    if (!LiveProp(g_piece)) return Verdict(Outcome::Fail, "the given piece is gone");
    if (++g_frame < kKeptFrames) return;
    Say("the brick stayed in hand and the piece lies, eid=%u", g_piece);
    SendToHost(s, Word::Report, {g_piece, g_brick});
    Go(Step::Done);
}

// The verb on both piles each frame until both end; the host's word then says how many bits there were.
void VacuumStep(coop::net::Session& s) {
    const KD::Seen seen = KD::Read();
    const uint32_t refused = (seen.replies - g_seen0.replies) - (seen.granted - g_seen0.granted);
    if (refused) return Verdict(Outcome::Fail, "a refusal line: %u asks refused", refused);
    Msg m;
    if (!TakeMsg(Word::Check, m)) {
        for (const uint32_t eid : {g_eid, g_other})
            if (void* const pile = LiveProp(eid)) TP::CallVacuumed(pile);
        Overdue(kActBoundMs, "the host never said the two piles ended");
        return;
    }
    if (LiveProp(g_eid) || LiveProp(g_other)) return Verdict(Outcome::Fail, "a pile stands here that ended on the host");
    const uint32_t asked = seen.asked - g_seen0.asked;
    if (asked != g_bits) return Verdict(Outcome::Fail, "asked %u times for %u bits", asked, g_bits);
    if (g_spawns.size() != g_bits)
        return Verdict(Outcome::Fail, "a piece on one peer: this guest has %zu pieces of %u", g_spawns.size(), g_bits);
    for (const uint32_t eid : g_spawns)
        if (!LiveProp(eid)) return Verdict(Outcome::Fail, "a piece on one peer: eid=%u does not stand here", eid);
    Say("both piles ended: %u asks for %u bits, %zu pieces", asked, g_bits, g_spawns.size());
    std::vector<uint32_t> report{g_lagMs};
    report.insert(report.end(), g_spawns.begin(), g_spawns.end());
    SendToHost(s, Word::Report, report);
    Go(Step::Done);
}

void LastStep(coop::net::Session& s) {
    const KD::Seen seen = KD::Read();
    const bool answered = seen.replies != g_seen0.replies;
    const bool gone = RQ::dev::RefusedCount(coop::net::PropActReason::Gone) != g_gone0;
    if (!answered) {
        Overdue(kActBoundMs, "the press was never answered");
        return;
    }
    if (!gone && seen.granted == g_seen0.granted) {
        const char* const why = RefusedSince(g_refusals0);
        return Verdict(Outcome::Fail, "refused for another reason than gone: %s", why ? why : "no reason");
    }
    const bool given = HG::dev::LastGiveEid() != g_give0;
    if (!gone && !given) {
        Overdue(kActBoundMs, "granted, and no give came");
        return;
    }
    // The host's word leaves after its pile ended, so the end has arrived here ahead of it: the pile is read only then.
    Msg m;
    if (!TakeMsg(Word::Check, m)) {
        Overdue(kActBoundMs, "the host never said its pile ended");
        return;
    }
    const bool pileGone = !LiveProp(g_eid);
    Say("answered: piece=%d gone=%d, the pile gone here=%d", given ? 1 : 0, gone ? 1 : 0, pileGone ? 1 : 0);
    SendToHost(s, Word::Report, {given ? 1u : 0u, gone ? 1u : 0u, pileGone ? 1u : 0u});
    Go(Step::Done);
}

void CheckStep(coop::net::Session& s) {
    Msg m;
    if (!TakeMsg(Word::Check, m)) {
        Overdue(kWordBoundMs, "the host never said what to check");
        return;
    }
    if (TheArm() == Arm::Broom) {
        if (m.args.size() < 3) return Verdict(Outcome::Invalid, "the host's broom word is short");
        void* const pile = LiveProp(m.args[0]);
        int a = 0, b = 0;
        if (pile) TP::ReadAmounts(pile, a, b);
        if (static_cast<uint32_t>(a) != m.args[1] || static_cast<uint32_t>(b) != m.args[2])
            return Verdict(Outcome::Fail, "the counts differ: %d/%d here, %u/%u on the host", a, b, m.args[1], m.args[2]);
        Say("the swept pile reads %d/%d, as the host's", a, b);
    } else {
        if (m.args.size() < 8) return Verdict(Outcome::Invalid, "the host's join word is short");
        const ue_wrap::FVector x{FromCm(m.args[0]), FromCm(m.args[1]), FromCm(m.args[2])};
        const ue_wrap::FVector y{FromCm(m.args[3]), FromCm(m.args[4]), FromCm(m.args[5])};
        if (PileNear(x, 30.f)) return Verdict(Outcome::Fail, "this guest has a copy of the emptied pile");
        void* const half = PileNear(y, 30.f);
        int a = 0, b = 0;
        if (!half || !TP::ReadAmounts(half, a, b) || static_cast<uint32_t>(a) != m.args[6] ||
            static_cast<uint32_t>(b) != m.args[7])
            return Verdict(Outcome::Fail, "the halved pile reads %d/%d (here=%d), the host's %u/%u", a, b, half ? 1 : 0,
                           m.args[6], m.args[7]);
        Say("no copy of the emptied pile, and the halved one reads %d/%d as the host's", a, b);
    }
    SendToHost(s, Word::Report, {1});
    Go(Step::Done);
}

}  // namespace

void GuestNoteSpawn(const coop::net::PropSpawnPayload& p) {
    if (g_step != Step::Vacuum || !IsHostEid(p.elementId)) return;
    const ue_wrap::FVector at{p.locX, p.locY, p.locZ};
    if (Dist(at, g_at) <= kSpawnNearCm || Dist(at, g_atOther) <= kSpawnNearCm) g_spawns.push_back(p.elementId);
}

void GuestTick(coop::net::Session& s) {
    if (Stopped() || g_step == Step::Done) return;
    void* const me = coop::players::Registry::Get().Local();
    if (!g_since) g_since = NowMs();
    if (!me) return;
    Msg m;
    switch (g_step) {
    case Step::Ready:
        if (!coop::dev::drill_peer::ClientSettled()) {
            Overdue(kSettleBoundMs, "the join never settled");
            return;
        }
        SendToHost(s, Word::Ready);
        return Go(TheArm() == Arm::Join ? Step::Check : Step::Pile);
    case Step::Pile:
        if (!TakeMsg(Word::Pile, m)) {
            Overdue(kWordBoundMs, "the host never named a place");
            return;
        }
        if (m.args.size() < 4) return Verdict(Outcome::Invalid, "the host's place word is short");
        g_eid = m.args[0];
        g_at = {FromCm(m.args[1]), FromCm(m.args[2]), FromCm(m.args[3])};
        if (!(TheArm() == Arm::Plate ? Stage(me, g_at, nullptr, kDeskBackSide, true)
                                     : Stage(me, g_at, LiveProp(g_eid), coop::players::Registry::Get().LocalPeerId())))
            return Verdict(Outcome::Invalid, "no NavMesh stand that sees the place, or the game's teleport did not run");
        return Go(Step::Landed);
    case Step::Landed: {
        if (!Landed(me)) {
            Overdue(kActBoundMs, "the guest never stood at its place");
            return;
        }
        Face(me, g_at);
        SendToHost(s, Word::Staged);
        return Go(TheArm() == Arm::Broom ? Step::Check : Step::Act);
    }
    case Step::Act:
        if (!TakeMsg(Word::Act, m)) {
            Overdue(kWordBoundMs, "the host never said to act");
            return;
        }
        return StartAct(me, m);
    case Step::Target: return TargetStep(me);
    case Step::Take:
        if (TakeTick(s, me)) Go(Step::Done);
        return;
    case Step::AwayBrick: return AwayBrickStep(me);
    case Step::AwayGive: return AwayGiveStep();
    case Step::AwayKept: return AwayKeptStep(s, me);
    case Step::Vacuum: return VacuumStep(s);
    case Step::Last: return LastStep(s);
    case Step::Check: return CheckStep(s);
    case Step::Done: return;
    }
}

void GuestReset() {
    g_step = Step::Ready;
    g_since = g_mark = 0;
    g_eid = g_other = g_bits = g_gone0 = g_give0 = g_piece = g_brick = g_lagMs = 0;
    g_refusals0 = {};
    g_at = g_atOther = {};
    g_spawns.clear();
    g_frame = 0;
    TakeReset();
}

}  // namespace coop::dev::pile_take_drill::detail
