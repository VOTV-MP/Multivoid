// coop/dev/pile_take_drill_take.cpp -- the guest's watch of one piece given into its hand (arms hand, brick, plate): the
// game's own verb on the pile, the stack or the desk, the host's give, the grip on a piece that was still falling, 60 frames
// by the hold point, 60 more held, and one use tap that drops it. See coop/dev/pile_take_drill.h.

#include "pile_take_drill_detail.h"

#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/drill_peer.h"
#include "coop/net/session.h"
#include "coop/props/hand_give.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/trash_pile.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/analog_desk.h"

#include <cstdio>
#include <string>

namespace coop::dev::pile_take_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace AD = ue_wrap::analog_desk;
namespace HG = coop::hand_give;

constexpr uint64_t kGiveBoundMs = 30000;
constexpr uint64_t kTakeBoundMs = 30000;
constexpr float kMovingCmS = 1.f;

enum class Phase { Give, Take, Held };

Phase g_phase = Phase::Give;
uint32_t g_target = 0;
uint32_t g_give0 = 0;
uint32_t g_piece = 0;
uint64_t g_mark = 0, g_since = 0;
int g_frame = 0;
bool g_fell = false;   // the copy was still in flight when the take found it
Refusals g_refusals0;

bool RunVerb(void* me) {
    if (TheArm() == Arm::Plate) {
        void* const desk = AD::Find();
        return desk && SetDeskLook(desk, 0) && PressE(desk, me);
    }
    void* const target = LiveProp(g_target);
    if (!target) return false;
    return TheArm() == Arm::Brick ? PressE(target, me) : CallPlayerGrabbed(target, me);
}

// The two numbers both peers compare: a pile's counts, a stack's bricks, the desk's plate bits.
bool ReadCounts(uint32_t& c1, uint32_t& c2) {
    c1 = c2 = 0;
    if (TheArm() == Arm::Plate) {
        uint8_t bits = 0;
        void* const desk = AD::Find();
        if (!desk || !AD::ReadPlates(desk, bits)) return false;
        c1 = bits;
        return true;
    }
    void* const target = LiveProp(g_target);
    if (TheArm() == Arm::Brick) {
        int n = 0;
        if (!ReadIntOf(target, L"bricks", n) || n < 0) return false;
        c1 = static_cast<uint32_t>(n);
        return true;
    }
    int a = 0, b = 0;
    if (!target || !ue_wrap::trash_pile::ReadAmounts(target, a, b)) return false;
    c1 = static_cast<uint32_t>(a);
    c2 = static_cast<uint32_t>(b);
    return true;
}

}  // namespace

bool TakeStart(void* me, uint32_t targetEid) {
    g_target = targetEid;
    Hands h;
    if (!ReadHands(me, h) || h.grab) {
        Verdict(Outcome::Invalid, "the guest's hand is not empty before the take");
        return false;
    }
    g_mark = coop::dev::drill_peer::LogSize();
    g_give0 = HG::dev::LastGiveEid();
    g_refusals0 = MarkRefusals();
    g_piece = 0;
    g_frame = 0;
    g_phase = Phase::Give;
    g_since = NowMs();
    std::vector<ue_wrap::CachedObjRef> born;
    const bool heard = BeginBirths();
    const bool ran = RunVerb(me);
    EndBirths(born);
    if (!ran || !heard) {
        Verdict(Outcome::Invalid, "the game's verb could not run (run=%d, births heard=%d)", ran ? 1 : 0, heard ? 1 : 0);
        return false;
    }
    for (const auto& ref : born) {
        void* const actor = ref.Get();
        if (!actor || !ue_wrap::prop::IsDescendantOfProp(actor)) continue;
        Verdict(Outcome::Fail, "a piece was born on this guest's own copy (%ls), which takes a peer id",
                R::ClassNameOf(actor).c_str());
        return false;
    }
    return true;
}

bool TakeTick(coop::net::Session& s, void* me) {
    if (g_phase == Phase::Give) {
        const uint32_t eid = HG::dev::LastGiveEid();
        if (eid == g_give0) {
            if (const char* why = RefusedSince(g_refusals0)) Verdict(Outcome::Fail, "the host refused the take: %s", why);
            else if (NowMs() - g_since > kGiveBoundMs) Verdict(Outcome::Invalid, "no give came from the host");
            return false;
        }
        if (!IsHostEid(eid)) {
            Verdict(Outcome::Fail, "the give names eid=%u, which is no host id", eid);
            return false;
        }
        g_piece = eid;
        g_phase = Phase::Take;
        g_since = NowMs();
        return false;
    }
    if (g_phase == Phase::Take) {
        char needle[48];
        std::snprintf(needle, sizeof(needle), "hand_give: eid=%u", g_piece);
        std::string line;
        if (!coop::dev::drill_peer::LineSince(g_mark, needle, line)) {
            if (NowMs() - g_since > kTakeBoundMs) Verdict(Outcome::Invalid, "the give of eid=%u was not handled", g_piece);
            return false;
        }
        const size_t from = line.find("hand_give:");
        if (line.find("taken into the hand") == std::string::npos) {
            Verdict(Outcome::Fail, "not gripped: %s", line.c_str() + (from == std::string::npos ? 0 : from));
            return false;
        }
        const HG::dev::Found found = HG::dev::LastFound();
        g_fell = found.parked || found.speed > kMovingCmS;
        Say("eid=%u (host id) was taken, %s when given: parked=%d speed=%.0f cm/s", g_piece, g_fell ? "in flight" : "at rest",
            found.parked ? 1 : 0, found.speed);
        // A piece off a pile is born falling; a brick or a cover may lie still, and is judged either way.
        if (!g_fell && TheArm() == Arm::Hand) {
            Verdict(Outcome::Invalid, "the piece was at rest when the give came: the grip on a falling piece was not measured");
            return false;
        }
        g_phase = Phase::Held;
        g_frame = 0;
        return false;
    }
    void* const piece = LiveProp(g_piece);
    Hands h;
    if (!piece || !ReadHands(me, h) || h.grab != piece) {
        SayLetGo(me, piece, g_frame);
        Verdict(Outcome::Fail, "dropped by itself at frame %d", g_frame);
        return false;
    }
    ++g_frame;
    if (g_frame == kNearFrame) {
        const float gap = SayHold(me, piece, g_frame);
        if (gap < 0.f) {
            Verdict(Outcome::Invalid, "the hold point could not be read");
            return false;
        }
        if (!Gripped(me, piece)) {
            Verdict(Outcome::Fail, "named in the hand and not gripped");
            return false;
        }
        if (gap >= kNearCm) {
            Verdict(Outcome::Fail, "stands %.0f cm from the hold point", gap);
            return false;
        }
    }
    if (g_frame < kHeldFrame) return false;
    if (!coop::director::CallOnPlayer(me, L"simulate_useReleased")) {
        Verdict(Outcome::Invalid, "the game's use tap could not run");
        return false;
    }
    if (!ReadHands(me, h) || h.grab == piece) {
        Verdict(Outcome::Fail, "still held after one use tap");
        return false;
    }
    uint32_t c1 = 0, c2 = 0;
    if (!ReadCounts(c1, c2)) {
        Verdict(Outcome::Invalid, "the counts could not be read after the take");
        return false;
    }
    Say("held %d frames, one use tap dropped it; counts %u/%u", g_frame, c1, c2);
    SendToHost(s, Word::Report, {g_piece, c1, c2, g_fell ? 1u : 0u});
    return true;
}

void TakeReset() {
    g_phase = Phase::Give;
    g_target = g_give0 = g_piece = 0;
    g_mark = g_since = 0;
    g_frame = 0;
    g_fell = false;
    g_refusals0 = {};
}

}  // namespace coop::dev::pile_take_drill::detail
