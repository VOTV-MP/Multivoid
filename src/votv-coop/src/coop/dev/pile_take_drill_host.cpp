// coop/dev/pile_take_drill_host.cpp -- the host's side: it picks and prepares what the guests act on, says when, and judges
// its own world against their reports. See coop/dev/pile_take_drill.h.

#include "pile_take_drill_detail.h"

#include "coop/dev/drill_peer.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_act_port_dev.h"
#include "coop/props/prop_act_state.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/trash_pile.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/desk/analog_desk.h"
#include "ue_wrap/engine/engine.h"

#include <algorithm>
#include <cstdint>

namespace coop::dev::pile_take_drill::detail {
namespace {

namespace E = ue_wrap::engine;
namespace OI = ue_wrap::object_index;
namespace AD = ue_wrap::analog_desk;
namespace TP = ue_wrap::trash_pile;
namespace KD = coop::prop_act_kit::dev;

constexpr uint64_t kGuestBoundMs = 300000;
constexpr uint64_t kActBoundMs = 120000;
constexpr float kPuppetNearCm = 400.f;
constexpr int kBirthTicks = 60;
constexpr int kStrokeTicks = 30;
constexpr int kAloneTicks = 60;

enum class Step { Guests, Prepare, Staged, Brick, Reports, Ends, Broom, JoinChange, JoinReady, Alone, Done };

Step g_step = Step::Guests;
uint64_t g_since = 0, g_mark = 0;
int g_ticks = 0;
std::vector<int> g_ready;     // guests that said their world settled
std::vector<int> g_guests;    // the arm's guests
std::vector<int> g_staged;    // of those, the ones standing at their place
std::vector<Msg> g_reports;
ue_wrap::CachedObjRef g_target, g_second, g_brick, g_piece;
ue_wrap::FVector g_at{}, g_atSecond{};
uint32_t g_eid = 0, g_bits = 0, g_asked0 = 0;
int g_a = 0, g_b = 0, g_joiner = -1;

void Go(Step step) {
    g_step = step;
    g_since = NowMs();
    g_ticks = 0;
}

bool Overdue(uint64_t boundMs, const char* what) {
    if (NowMs() - g_since <= boundMs) return false;
    Verdict(Outcome::Invalid, "%s", what);
    return true;
}

bool Has(const std::vector<int>& v, int slot) { return std::find(v.begin(), v.end(), slot) != v.end(); }

void* PuppetBody(int slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

bool Where(void* actor, ue_wrap::FVector& out) { return actor && E::TryGetActorLocation(actor, out); }

void SendPlace(coop::net::Session& s) {
    for (const int slot : g_guests) SendToGuest(s, slot, Word::Pile, {g_eid, Cm(g_at.X), Cm(g_at.Y), Cm(g_at.Z)});
}

void SendAct(coop::net::Session& s, const std::vector<uint32_t>& args) {
    for (const int slot : g_guests) SendToGuest(s, slot, Word::Act, args);
}

// What the guests are to act on, once it stands here with an element id; false while it does not yet.
bool Prepare(coop::net::Session& s) {
    ue_wrap::FVector from{};
    if (!Where(PuppetBody(g_guests[0]), from)) return false;
    const Arm arm = TheArm();
    if (arm == Arm::Plate) {
        void* const desk = AD::Find();
        void* const mesh = desk ? AD::PlateMesh(desk, 0) : nullptr;
        uint8_t bits = 0;
        if (!mesh || !E::TryGetComponentLocation(mesh, g_at) || !AD::ReadPlates(desk, bits)) return false;
        if (!(bits & 1u)) {
            Verdict(Outcome::Invalid, "the desk's plate 0 is off on the host");
            return false;
        }
        if (!(bits & 0x10u) && (!SetDeskLook(desk, 0) || !ue_wrap::component_calls::CallParamlessNamed(desk, L"unscrewPanel"))) {
            Verdict(Outcome::Invalid, "the host could not unbolt plate 0");
            return false;
        }
        g_eid = 0;
    } else {
        void* target = g_target.Get();
        if (!target) {
            if (arm == Arm::Brick) {
                target = StackNear(from);
            } else if (arm == Arm::Vacuum) {
                void* mate = nullptr;
                target = PickPair(from, mate);
                g_second.Set(mate);
            } else if (arm == Arm::Hand) {
                target = NearestRekeyedPile(from, 2);
            } else {
                target = NearestPile(from, arm == Arm::Last ? 1 : arm == Arm::Broom ? 6 : 2, nullptr, true);
            }
            if (!target) return false;
            g_target.Set(target);
            if (arm == Arm::Last) {
                if (!TP::WriteAmounts(target, 1, 0)) {
                    Verdict(Outcome::Invalid, "the pile could not be written to one bit");
                    return false;
                }
                coop::prop_act_state::Changed(target);
            }
        }
        g_eid = EidOf(target);
        if (!g_eid || !Where(target, g_at)) return false;
    }
    SendPlace(s);
    return true;
}

void Staged(coop::net::Session& s) {
    Msg m;
    while (TakeMsg(Word::Staged, m))
        if (Has(g_guests, m.slot) && !Has(g_staged, m.slot)) g_staged.push_back(m.slot);
    bool all = g_staged.size() == g_guests.size();
    for (const int slot : g_guests) {
        ue_wrap::FVector at{};
        all = all && Where(PuppetBody(slot), at) && Dist(at, g_at) <= kPuppetNearCm;
    }
    if (!all) {
        Overdue(kActBoundMs, "the guests never stood at their places");
        return;
    }
    switch (TheArm()) {
    case Arm::Away: {
        ue_wrap::FVector at{};
        void* const body = PuppetBody(g_guests[0]);
        if (!Where(body, at)) return;
        const ue_wrap::FVector fwd = E::GetActorForwardVector(body);
        void* const brick = SpawnBrick({at.X + fwd.X * 100.f, at.Y + fwd.Y * 100.f, at.Z});
        if (!brick) return Verdict(Outcome::Invalid, "the host could not spawn a brick");
        g_brick.Set(brick);
        return Go(Step::Brick);
    }
    case Arm::Vacuum: {
        void* const second = g_second.Get();
        int a = 0, b = 0;
        if (!PileTotal(g_target.Get(), a) || !PileTotal(second, b) || !EidOf(second))
            return Verdict(Outcome::Invalid, "the two piles are not both here");
        g_bits = static_cast<uint32_t>(a + b);
        SendAct(s, {EidOf(second), g_bits});
        return Go(Step::Ends);
    }
    case Arm::Broom: {
        void* const pile = g_target.Get();
        if (!pile || !TP::ReadAmounts(pile, g_a, g_b) || !CallBroomed(pile, g_at))
            return Verdict(Outcome::Invalid, "the host's broom stroke could not run");
        return Go(Step::Broom);
    }
    case Arm::Last:
        SendAct(s, {});
        return Go(Step::Ends);
    default:
        SendAct(s, {});
        return Go(Step::Reports);
    }
}

void BrickStep(coop::net::Session& s) {
    const uint32_t eid = EidOf(g_brick.Get());
    if (!eid) {
        Overdue(kActBoundMs, "the host's brick never took an element id");
        return;
    }
    SendAct(s, {eid});
    Go(Step::Reports);
}

void Reports() {
    Msg m;
    while (TakeMsg(Word::Report, m))
        if (Has(g_guests, m.slot)) g_reports.push_back(m);
    if (g_reports.size() < g_guests.size()) {
        Overdue(kActBoundMs, "the guests never reported");
        return;
    }
    Judge(g_reports, g_target.Get(), g_bits);
}

// The vacuum's two piles, or the last bit's one, end on the host; then the guests are told to look.
void EndsStep(coop::net::Session& s) {
    if (g_target.Get() || g_second.Get()) {
        g_ticks = 0;
        Overdue(kActBoundMs, "the piles acted on never ended on the host");
        return;
    }
    // The births the last take queued leave before this word, so the guest's count of pieces is final when it hears it.
    if (++g_ticks < kBirthTicks) return;
    for (const int slot : g_guests) SendToGuest(s, slot, Word::Check, {g_bits});
    Go(Step::Reports);
}

void BroomStep(coop::net::Session& s) {
    void* const pile = g_target.Get();
    int a = 0, b = 0;
    if (pile && !TP::ReadAmounts(pile, a, b)) return;
    if (pile && a == g_a && b == g_b) {
        Overdue(kActBoundMs, "the stroke took nothing from the pile");
        return;
    }
    if (++g_ticks < kStrokeTicks) return;
    Say("the stroke left %d/%d of %d/%d", a, b, g_a, g_b);
    for (const int slot : g_guests)
        SendToGuest(s, slot, Word::Check, {g_eid, static_cast<uint32_t>(a), static_cast<uint32_t>(b)});
    Go(Step::Reports);
}

// The arm's join: one guest in the world, another joining.
void JoinGuests(coop::net::Session& s) {
    int observer = -1, joiner = -1;
    for (int slot = 1; slot < coop::net::kMaxPeers; ++slot) {
        if (s.IsSlotWorldReady(slot) && Has(g_ready, slot)) observer = slot;
        else if (s.IsSlotConnected(slot) && !s.IsSlotWorldReady(slot)) joiner = slot;
    }
    ue_wrap::FVector from{};
    if (observer < 0 || joiner < 0 || !Where(PuppetBody(observer), from)) {
        Overdue(kGuestBoundMs, "no guest joined while another was in the world");
        return;
    }
    void* const x = NearestPile(from, 1, nullptr, false);
    void* const y = x ? NearestPile(from, 2, x, false) : nullptr;
    int total = 0;
    if (!y || !PileTotal(y, total) || !Where(x, g_at) || !Where(y, g_atSecond))
        return Verdict(Outcome::Invalid, "no two piles to empty and halve");
    g_target.Set(x);
    g_second.Set(y);
    g_bits = static_cast<uint32_t>(total / 2);   // the bits the halved pile keeps
    g_guests = {observer, joiner};
    g_joiner = joiner;
    Say("slot %d is joining beside slot %d: emptying one pile and halving another", joiner, observer);
    Go(Step::JoinChange);
}

void JoinChange(coop::net::Session& s) {
    if (void* const x = g_target.Get()) {
        TP::CallVacuumed(x);
        Overdue(kActBoundMs, "the first pile never ended");
        return;
    }
    int total = 0;
    void* const y = g_second.Get();
    if (!PileTotal(y, total)) return Verdict(Outcome::Invalid, "the pile to halve is gone");
    if (static_cast<uint32_t>(total) > g_bits) {
        TP::CallVacuumed(y);
        Overdue(kActBoundMs, "the second pile never halved");
        return;
    }
    if (s.IsSlotWorldReady(g_joiner)) return Verdict(Outcome::Invalid, "the join ended before the piles were changed");
    Go(Step::JoinReady);
}

void JoinReady(coop::net::Session& s) {
    bool all = true;
    for (const int slot : g_guests) all = all && s.IsSlotWorldReady(slot) && Has(g_ready, slot);
    if (!all) {
        Overdue(kGuestBoundMs, "the joiner never settled");
        return;
    }
    int a = 0, b = 0;
    void* const y = g_second.Get();
    if (!y || !TP::ReadAmounts(y, a, b)) return Verdict(Outcome::Invalid, "the halved pile is gone on the host");
    for (const int slot : g_guests)
        SendToGuest(s, slot, Word::Check,
                    {Cm(g_at.X), Cm(g_at.Y), Cm(g_at.Z), Cm(g_atSecond.X), Cm(g_atSecond.Y), Cm(g_atSecond.Z),
                     static_cast<uint32_t>(a), static_cast<uint32_t>(b)});
    Go(Step::Reports);
}

// A host with no guest takes by the game's own body: no ask, no give, the piece the host's own.
void AloneStart() {
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector from{};
    if (!coop::host_world_settle::Settled() || !OI::IsSeeded() || OI::Backlog() != 0 || !Where(me, from)) {
        Overdue(kGuestBoundMs, "the host's world never settled");
        return;
    }
    void* const pile = NearestPile(from, 2, nullptr, false);
    Hands h;
    if (!pile || !ReadHands(me, h) || h.grab || !TP::ReadAmounts(pile, g_a, g_b)) {
        Overdue(kActBoundMs, "no pile to take from with empty hands");
        return;
    }
    g_target.Set(pile);
    g_mark = coop::dev::drill_peer::LogSize();
    g_asked0 = KD::Read().asked;
    std::vector<ue_wrap::CachedObjRef> born;
    const bool heard = BeginBirths();
    const bool ran = CallPlayerGrabbed(pile, me);
    EndBirths(born);
    for (const auto& ref : born)
        if (void* const a = ref.Get(); a && ue_wrap::prop::IsDescendantOfProp(a)) g_piece.Set(a);
    if (!ran || !heard) return Verdict(Outcome::Invalid, "the host's take could not run");
    if (!g_piece.Get()) return Verdict(Outcome::Fail, "the host's take made no piece");
    Go(Step::Alone);
}

void AloneStep() {
    if (++g_ticks < kAloneTicks) return;
    void* const me = coop::players::Registry::Get().Local();
    void* const piece = g_piece.Get();
    int a = 0, b = 0;
    void* const pile = g_target.Get();
    Hands h;
    if (!piece || !pile || !TP::ReadAmounts(pile, a, b) || !ReadHands(me, h))
        return Verdict(Outcome::Invalid, "the host's take could not be read");
    if (h.grab != piece || a + b != g_a + g_b - 1)
        return Verdict(Outcome::Fail, "the host's take: in hand=%d, counts %d/%d from %d/%d", h.grab == piece ? 1 : 0, a, b,
                       g_a, g_b);
    if (KD::Read().asked != g_asked0 || coop::dev::drill_peer::LoggedSince(g_mark, "hand_give:"))
        return Verdict(Outcome::Fail, "the host's own take asked or sent something");
    Verdict(Outcome::Pass, "the host's own take put the piece in its hand, asking and sending nothing");
}

}  // namespace

void HostTick(coop::net::Session& s) {
    if (Stopped() || g_step == Step::Done) return;
    if (!g_since) g_since = NowMs();
    if (TheArm() == Arm::Alone) return g_step == Step::Alone ? AloneStep() : AloneStart();
    Msg m;
    while (TakeMsg(Word::Ready, m))
        if (!Has(g_ready, m.slot)) g_ready.push_back(m.slot);
    switch (g_step) {
    case Step::Guests: {
        if (TheArm() == Arm::Join) return JoinGuests(s);
        const size_t wanted = TheArm() == Arm::Last ? 2 : 1;
        for (const int slot : g_ready)
            if (g_guests.size() < wanted && s.IsSlotWorldReady(slot) && !Has(g_guests, slot)) g_guests.push_back(slot);
        if (g_guests.size() < wanted) {
            Overdue(kGuestBoundMs, "the guests never settled");
            return;
        }
        return Go(Step::Prepare);
    }
    case Step::Prepare:
        if (Prepare(s)) Go(Step::Staged);
        else Overdue(kActBoundMs, NoPick("nothing fit to act on near the guest").c_str());
        return;
    case Step::Staged: return Staged(s);
    case Step::Brick: return BrickStep(s);
    case Step::Reports: return Reports();
    case Step::Ends: return EndsStep(s);
    case Step::Broom: return BroomStep(s);
    case Step::JoinChange: return JoinChange(s);
    case Step::JoinReady: return JoinReady(s);
    default: return;
    }
}

void HostReset() {
    g_step = Step::Guests;
    g_since = g_mark = 0;
    g_ticks = 0;
    g_ready.clear();
    g_guests.clear();
    g_staged.clear();
    g_reports.clear();
    g_target.Reset();
    g_second.Reset();
    g_brick.Reset();
    g_piece.Reset();
    g_at = g_atSecond = {};
    g_eid = g_bits = g_asked0 = 0;
    g_a = g_b = 0;
    g_joiner = -1;
    PickReset();
}

}  // namespace coop::dev::pile_take_drill::detail
