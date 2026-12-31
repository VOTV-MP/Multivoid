// coop/dev/charger_drill_guest.cpp -- the guest's side: it walks to the host, then does what each of the host's words
// asks and reports what its own copy, inventory and hand hold. The guest that came back reports its copy alone.

#include "charger_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/director.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/join_membership_sweep.h"
#include "coop/props/prop_act_request.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <memory>

namespace coop::dev::charger_drill::detail {

namespace {

namespace RQ = coop::prop_act_request;

constexpr float kReachCm = 150.f;
constexpr int kWalkDeadlineS = 180;

enum class St { Join, Walk, Idle, Copy, Ask, Hand, Over };

St g_st = St::Join;
uint64_t g_since = 0;                  // the step's start, for its bound
Word g_command = Word::Report;         // what is being done
uint32_t g_slot = 0, g_number = 0;
uint32_t g_eid = 0;
std::vector<std::wstring> g_before;    // the inventory's batteries on arrival
std::shared_ptr<coop::director::BackgroundWalk> g_walk;

bool SecondLife() {
    static const bool second = coop::config::ResolveInt(::coop::config_registry::rows::charger_drill_life) == 2;
    return second;
}

void Go(St st) {
    g_st = st;
    g_since = Now();
}

bool Late(uint64_t bound = kBoundMs) { return g_since && Now() - g_since > bound; }

void Missing(Miss what) {
    g_st = St::Over;
    Invalid(what);
}

void* Copy() { return g_eid ? coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_eid)) : nullptr; }

void Arrive(bool ok) {
    g_walk.reset();
    if (!InventoryKeys(g_before)) return Missing(Miss::Inventory);
    Send(Word::Arrived, ok ? 1u : 0u);
    Go(St::Idle);
}

void Report() {
    Slots s{};
    std::vector<float> stored;
    if (!ReadSlots(Copy(), s)) return Missing(Miss::Fields);
    if (!SecondLife() && !InventoryNew(g_before, stored)) return Missing(Miss::Inventory);
    for (int i = 0; i < kSlots; ++i) Send(Word::Slot, (static_cast<uint32_t>(i) << 16) | EnergyWord(s.b[i]));
    Send(Word::Plugged, static_cast<uint32_t>(s.plugged));
    Send(Word::InvCount, static_cast<uint32_t>(stored.size()));
    Send(Word::InvEnergy, stored.empty() ? 0u : EnergyWord(stored.front()));
    Send(Word::Hand, HandBattery(nullptr) ? 1u : 0u);
    Send(Word::Done, g_number);
    Fact("guest: report %u -- copy %.1f %.1f %.1f %.1f plugged %d, inventory %zu, hand %d", g_number, s.b[0], s.b[1],
         s.b[2], s.b[3], s.plugged, stored.size(), HandBattery(nullptr) ? 1 : 0);
    Go(St::Idle);
}

void Leave(coop::net::Session& session) {
    g_st = St::Over;
    coop::net::Session* const s = &session;
    ue_wrap::game_thread::Post([s] {
        if (!s->running()) return;
        UE_LOGI("[CHARGER] guest: life 1 is over");
        coop::net_pump::FleeAfterGameTravel(*s, "charger drill: life 1 leaves for the rejoin");
    });
}

void TakeWords(coop::net::Session& session) {
    Word w{};
    uint32_t a = 0;
    while (g_st == St::Idle && NextWord(w, a)) {
        switch (w) {
        case Word::ChargerLow: g_eid = a; break;
        case Word::ChargerHigh: g_eid |= a << 16; break;
        case Word::Report:
        case Word::Take:
        case Word::Put:
        case Word::TakeHeld:
        case Word::Release:
        case Word::AwaitHand:
            g_command = w;
            g_slot = a & 0xFFu;
            g_number = a >> 8;
            return Go(w == Word::AwaitHand ? St::Hand : St::Copy);
        case Word::Leave:
            return Leave(session);
        default: break;
        }
    }
}

// The command's act, once the copy stands and no ask is open.
void Act() {
    void* const charger = Copy();
    if (!charger || RQ::dev::PendingId() != 0 || !Me()) {
        if (Late()) Missing(charger ? Miss::NoAsk : Miss::NoCopy);
        return;
    }
    if (g_command == Word::Report) return Report();
    if (g_command == Word::Release) {
        RQ::dev::ReleaseHeldCommits();
        RQ::dev::HoldCommits(false);
        return Report();
    }
    if (g_command == Word::TakeHeld) RQ::dev::HoldCommits(true);
    if (!PressSlot(charger, static_cast<int>(g_slot))) return Missing(Miss::PressStub);
    Go(St::Ask);
}

}  // namespace

void GuestTick(coop::net::Session& session) {
    switch (g_st) {
    case St::Join: {
        if (!coop::net_pump::HasAnnouncedWorldReady() || coop::join_progress::Active() || !Me()) return;
        if (SecondLife()) {
            if (!coop::join_membership_sweep::HasLoadTailQuiesced()) return;
            Send(Word::Back);
            return Go(St::Idle);
        }
        if (!g_since) g_since = Now();
        coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
        ue_wrap::FVector at{};
        if (!host || !host->valid() || !host->TryGetLocation(at)) {
            if (Late()) Missing(Miss::HostUnseen);
            return;
        }
        g_walk = coop::director::StartBackgroundWalk(at, kReachCm, kWalkDeadlineS);
        if (!g_walk) return Arrive(false);
        return Go(St::Walk);
    }
    case St::Walk: {
        const int state = g_walk->state.load();
        if (state == 1) return Arrive(true);
        if (state == 2) return Arrive(false);
        if (!Late(kWalkBoundMs)) return;
        coop::director::CancelBackgroundWalk(*g_walk);
        return Arrive(false);
    }
    case St::Idle: return TakeWords(session);
    case St::Copy: return Act();
    case St::Ask:
        // The ask opened inside the press; its record closes once the granted verb has replayed or was refused.
        if (RQ::dev::PendingId() == 0) return Report();
        if (Late()) Missing(Miss::NoAsk);
        return;
    case St::Hand:
        if (HandBattery(nullptr) && RQ::dev::PendingId() == 0) return Report();
        if (Late()) Missing(Miss::GuestHold);
        return;
    case St::Over: return;
    }
}

void GuestReset() {
    RQ::dev::HoldCommits(false);
    g_st = St::Join;
    g_since = 0;
    g_eid = 0;
    g_before.clear();
    g_walk.reset();
}

}  // namespace coop::dev::charger_drill::detail
