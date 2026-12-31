// coop/dev/ask_stuck_drill_host.cpp -- the host's steps, each started by the guest's word or by the host's own event: it
// puts the crowbars between the two players, sends their ids, holds the arm's cause when the guest says it is ready, logs
// what the judge did for every ask, lets the cause go and judges the letters. A bound only says what was not measured.
//
// The drill ticks ahead of the take judge (coop/prop_act_host) in the pump, and the guest's ready word travels ahead of
// its first ask on the same ordered lane, so the cause is held before that ask is judged.

#include "ask_stuck_drill_detail.h"

#include "coop/element/intent_authority.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/container_contents_sync.h"
#include "coop/props/prop_act_host.h"
#include "coop/props/prop_hold.h"
#include "coop/props/prop_snapshot.h"
#include "coop/save/join_window_baseline.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/engine/engine.h"

#include <cstdio>

namespace coop::dev::ask_stuck_drill::detail {

bool GuestStands(coop::net::Session& session, ue_wrap::FVector& me, ue_wrap::FVector& guest) {
    if (!session.IsSlotWorldReady(kGuestSlot) || !coop::prop_snapshot::IsBracketClosed(kGuestSlot) ||
        coop::join_window_baseline::IsLateWindowOpen(kGuestSlot) || !Me() ||
        !ue_wrap::engine::TryGetActorLocation(Me(), me))
        return false;
    coop::RemotePlayer* const puppet = coop::players::Registry::Get().Puppet(kGuestSlot);
    return puppet && puppet->valid() && puppet->HasPose() && puppet->TryGetLocation(guest);
}

namespace {

namespace PAH = coop::prop_act_host;
namespace CC  = coop::props::container_contents_sync;
constexpr uint8_t kGuest = static_cast<uint8_t>(kGuestSlot);

enum class St { Arm, Eids, Baseline, BaselineGone, Ready, Held, Released, After };

St g_st = St::Arm;
uint64_t g_since = 0;                             // the step's start, for its bound
ue_wrap::CachedObjRef g_prop[kProps + 1];         // [0] is the box
uint32_t g_eid[kProps + 1] = {};
ue_wrap::CachedObjRef g_switch;
uint32_t g_switchHash = 0;
bool g_filled = false, g_released = false;
bool g_holding = false;                           // the arm's cause is held now
uint32_t g_waitsBase[static_cast<int>(PAH::WaitCause::kCount)] = {};
uint32_t g_answersBase = 0;
char g_letters[kAsks + 1] = {};                   // the four asks' letters, in order

void Go(St st) {
    g_st = st;
    g_since = Now();
}

bool Late(uint64_t bound = kBoundMs) { return g_since && Now() - g_since > bound; }

uint32_t Waited(PAH::WaitCause c) {
    return PAH::WaitsOf(kGuestSlot, c) - g_waitsBase[static_cast<int>(c)];
}

// Wait for the guest's world and body, then put everything down.
void Setup(coop::net::Session& session) {
    ue_wrap::FVector me{}, guest{};
    if (!GuestStands(session, me, guest)) {
        if (Late(kJoinBoundMs)) Invalid(Miss::GuestNeverReady);
        return;
    }
    for (int i = 1; i <= kProps; ++i) {
        g_prop[i].Set(SpawnCrowbar(me, guest, i));
        if (!g_prop[i].Get()) return Invalid(Miss::Spawn);
    }
    if (CurrentArm() == Arm::Contents) {
        g_prop[kBoxIndex].Set(SpawnBox(me, guest));
        if (!g_prop[kBoxIndex].Get()) return Invalid(Miss::Spawn);
    }
    g_switch.Set(PickSwitch(g_switchHash));
    Fact("host: arm %s, %d crowbars between the players%s, light switch %s", ArmName(CurrentArm()), kProps,
         CurrentArm() == Arm::Contents ? " and a gem box" : "", g_switch.Get() ? "picked" : "none (unread)");
    Go(St::Eids);
}

// Every prop has its id; the box is filled by its own addObject and its contents have gone out. Then the guest is told.
void Publish() {
    for (int i = 1; i <= kProps; ++i) {
        g_eid[i] = EidOf(g_prop[i].Get());
        if (!g_eid[i]) {
            if (Late()) Invalid(Miss::NoEid);
            return;
        }
    }
    if (CurrentArm() == Arm::Contents) {
        void* const box = g_prop[kBoxIndex].Get();
        g_eid[kBoxIndex] = EidOf(box);
        if (!g_eid[kBoxIndex] || !BoxBound(box)) {
            if (Late()) Invalid(g_eid[kBoxIndex] ? Miss::Fill : Miss::NoEid);
            return;
        }
        if (!g_filled) {
            if (!FillBox(box)) return Invalid(Miss::Fill);
            g_filled = true;
            return;
        }
        if (CC::OwedToSlot(g_eid[kBoxIndex], kGuestSlot)) {
            if (Late()) Invalid(Miss::ContentsNeverSent);
            return;
        }
    }
    for (int i = kBoxIndex; i <= kProps; ++i) {
        if (!g_eid[i]) continue;
        SendEid(i, g_eid[i]);
    }
    Send(Word::Switch, g_switch.Get() ? g_switchHash : 0u);
    Send(Word::Prepare);
    Go(St::Baseline);
}

void Hold(coop::net::Session& session) {
    for (int c = 0; c < static_cast<int>(PAH::WaitCause::kCount); ++c)
        g_waitsBase[c] = PAH::WaitsOf(kGuestSlot, static_cast<PAH::WaitCause>(c));
    g_answersBase = PAH::AnsweredTotal(kGuestSlot);
    switch (CurrentArm()) {
    case Arm::Ready:    session.MarkSlotWorldReady(kGuestSlot, false); break;
    case Arm::Body:     coop::element::dev::HoldNoBody(kGuest, true); break;
    case Arm::Contents: CC::dev::HoldOwed(g_eid[kBoxIndex], true); break;
    case Arm::Gate:     session.OpenJoinGateForSnapshot(kGuestSlot); break;
    case Arm::Reservation:   // the guest holds its own commit
    case Arm::Again:         // holds nothing, and ticks in its own unit
    case Arm::Off:
        break;
    }
    g_holding = true;
    Fact("host: the guest is ready; %s is held", ArmName(CurrentArm()));
}

bool CauseHappened(coop::net::Session& session) {
    switch (CurrentArm()) {
    case Arm::Ready:       return Waited(PAH::WaitCause::NotReady) > 0;
    case Arm::Reservation: return Waited(PAH::WaitCause::Reservation) > 0;
    case Arm::Body:        return Waited(PAH::WaitCause::NoBody) > 0;
    case Arm::Contents:    return Waited(PAH::WaitCause::Contents) > 0;
    case Arm::Gate:        return !session.SlotBacklogClear(kGuestSlot);
    case Arm::Again:
    case Arm::Off:         break;
    }
    return false;
}

void SayAsk(int index, End end, uint32_t ms) {
    Fact("host: ask %d -> %c after %u ms; since the cause: waits notready=%u reservation=%u contents=%u nobody=%u, "
         "queued %zu, answers sent %u",
         index, Letter(end), ms, Waited(PAH::WaitCause::NotReady), Waited(PAH::WaitCause::Reservation),
         Waited(PAH::WaitCause::Contents), Waited(PAH::WaitCause::NoBody), PAH::QueuedOf(kGuestSlot),
         PAH::AnsweredTotal(kGuestSlot) - g_answersBase);
}

void Judge(End after) {
    bool answered = true;
    for (const char l : g_letters)
        if (l == Letter(End::Waited) || l == Letter(End::AtOnce)) answered = false;
    char text[64];
    std::snprintf(text, sizeof(text), "asks=%s after=%c", g_letters, Letter(after));
    Fact("%s: %s", ArmName(CurrentArm()), text);
    Verdict(answered && after == End::Granted, text);
}

void OnAskEnd(uint32_t arg) {
    const int index = static_cast<int>(arg >> 20);
    const End end = static_cast<End>((arg >> 16) & 0xFu);
    SayAsk(index, end, arg & 0xFFFFu);
    if (g_st == St::Held && index >= kFirstAsk && index <= kLastAsk) {
        g_letters[index - kFirstAsk] = Letter(end);
        g_since = Now();
    } else if (g_st == St::After && index == kAfterAsk) {
        Judge(end);
    }
}

// The guest's second ask is made: what else it misses while the cause is held.
void SayTheRest() {
    const int before = GroupOn(g_switch.Get());
    SayChat();
    const bool pressed = PressSwitch(g_switch.Get());
    Fact("host: a chat line said; switch %s, its group %d -> %d", pressed ? "used" : "not used", before,
         GroupOn(g_switch.Get()));
}

void Drain(coop::net::Session& session) {
    Word w{};
    uint32_t a = 0;
    while (!Over() && NextWord(w, a)) {
        switch (w) {
        case Word::Missed: Invalid(static_cast<Miss>(a)); break;
        case Word::Baseline:
            if (g_st != St::Baseline) break;
            if (static_cast<End>(a) != End::Granted) Invalid(Miss::Baseline);
            else Go(St::BaselineGone);
            break;
        case Word::Ready:
            if (g_st != St::Ready) break;
            Hold(session);
            Go(St::Held);
            break;
        case Word::AskMade:
            if (g_st != St::Held) break;
            g_since = Now();
            if (static_cast<int>(a) == kFirstAsk) SayTheRest();
            break;
        case Word::AskEnd: OnAskEnd(a); break;
        case Word::AsksDone:
            if (g_st != St::Held) break;
            if (!CauseHappened(session)) {
                Invalid(Miss::CauseAbsent);
                break;
            }
            HostLetGo(&session);
            Fact("host: the cause is let go, queued %zu", PAH::QueuedOf(kGuestSlot));
            Send(Word::LetGo);
            Go(St::Released);
            break;
        case Word::Released:
            if (g_st == St::Released) g_released = true;
            break;
        default: break;
        }
    }
}

}  // namespace

void HostTick(coop::net::Session& session) {
    Drain(session);
    if (Over()) return;
    switch (g_st) {
    case St::Arm:
        if (!g_since) g_since = Now();
        return Setup(session);
    case St::Eids: return Publish();
    case St::Baseline:
    case St::Ready:
    case St::Held:
        if (Late()) Invalid(Miss::GuestSilent);
        return;
    case St::BaselineGone:
        // The guest's commit is ahead of its report on the lane; the host's crowbar goes with it.
        if (CopyOf(g_eid[1])) {
            if (Late()) Invalid(Miss::BaselineLeft);
            return;
        }
        Send(Word::Go);
        return Go(St::Ready);
    case St::Released:
        // Every ask queued under the cause is judged, and no take is left reserved, before the last ask is made.
        if (!g_released || PAH::QueuedOf(kGuestSlot) != 0 || coop::prop_hold::HoldsReservation(kGuestSlot)) {
            if (Late()) Invalid(g_released ? Miss::QueueNeverDrained : Miss::GuestSilent);
            return;
        }
        Send(Word::After);
        return Go(St::After);
    case St::After:
        if (Late()) Invalid(Miss::GuestSilent);
        return;
    }
}

void HostLetGo(coop::net::Session* session) {
    if (!g_holding) return;
    g_holding = false;
    switch (CurrentArm()) {
    case Arm::Ready:
        if (session && session->IsSlotConnected(kGuestSlot)) session->MarkSlotWorldReady(kGuestSlot, true);
        break;
    case Arm::Body:     coop::element::dev::HoldNoBody(kGuest, false); break;
    case Arm::Contents: CC::dev::HoldOwed(g_eid[kBoxIndex], false); break;
    case Arm::Gate:
        if (session) session->CloseJoinGate(kGuestSlot);
        break;
    case Arm::Reservation:
    case Arm::Again:
    case Arm::Off:
        break;
    }
}

void HostReset() {
    g_st = St::Arm;
    g_since = 0;
    for (auto& p : g_prop) p.Set(nullptr);
    for (auto& e : g_eid) e = 0;
    g_switch.Set(nullptr);
    g_switchHash = 0;
    g_filled = g_released = false;
    for (auto& l : g_letters) l = 0;
}

}  // namespace coop::dev::ask_stuck_drill::detail
