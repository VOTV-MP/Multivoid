// coop/dev/cremator_fuel_drill_client.cpp -- the client's steps of the cremator fuel drill: the valve arm's director walk and press
// (as a player's E does: the look-at flag, then the press verb), the fill arm's judgement of a can the host's pour filled, the
// cangate arm's forged records, and a joiner's judgement of its copy of a pouring machine. Each verdict is said where the host's
// word is applied. See coop/dev/cremator_fuel_drill.h.

#include "cremator_fuel_drill_detail.h"

#include "coop/dev/director/director.h"
#include "coop/dev/drill_marker.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_save_data.h"
#include "coop/props/remote_prop.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/actors/gas_can.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/cremator.h"
#include "ue_wrap/devices/door.h"

#include <cmath>
#include <memory>
#include <string>

namespace coop::dev::cremator_fuel_drill::detail {

namespace DM = coop::dev::drill_marker;
namespace C  = ue_wrap::cremator;
namespace D  = ue_wrap::door;
namespace GC = ue_wrap::gas_can;
namespace R  = ue_wrap::reflection;

static_assert(D::kUseAction == C::kPressAction, "the press verb's action is the handle's and the valve's");

namespace {

enum class CSt { WaitReady, WaitWords, Walk, Press, WaitData, WaitJoinWords, Finished };
CSt g_c = CSt::WaitReady;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;
uint32_t g_word = 0, g_canEid = 0;
uint64_t g_stepAt = 0;
float g_canBefore = 0.f;   // the fill arm: this client's copy of the can when it first held a mirror

void Go(CSt s) {
    g_c = s;
    g_stepAt = Now();
}

bool Late(const char* why, uint64_t boundMs) {
    if (Now() - g_stepAt <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

bool MayStart() {
    return coop::net_pump::HasAnnouncedWorldReady() && coop::join_progress::CurrentPhase() == coop::join_progress::Phase::Idle;
}

void* Can() { return coop::element::LivePropActor(static_cast<coop::element::ElementId>(g_canEid)); }

// The valve arm: the director walks this client to the machine's handle, then it presses the valve as the player's look-at and E do.
void StartWalk() {
    void* const c = MachineOfWord(g_word);
    ue_wrap::FVector at{};
    if (!c) {
        Late("this client's lane holds no cremator the host's word names", kBoundMs);
        return;
    }
    if (!C::HandleLocation(c, at)) return Invalid("the machine's handle does not read");
    g_walk = coop::director::StartBackgroundWalk(at, kReachCm, kWalkDeadlineS);
    if (!g_walk) return Invalid("the walk to the machine did not start");
    Fact("walking to the machine's handle by the director");
    Go(CSt::Walk);
}

// The press: lookingAt_valve as the player's look-at sets it, then the press verb with the player, the call the E key ends in. On a
// client the guard refuses its body and asks the host (action 2 or 3); with the red, the body runs here and asks nothing.
void PressValve(coop::net::Session& s, void* me) {
    void* const c = MachineOfWord(g_word);
    if (!c) return Invalid("the machine left this client's world");
    if (!C::WriteLookingAtHandle(c, false) || !C::WriteLookingAtValve(c, true) || !D::CallPress(c, me, D::kUseAction))
        return Invalid("the valve press did not run on the copy");
    DM::Send(s, DM::Tag::kCrematorFuel, kPressed);
    Fact("pressed the valve of the copy and told the host");
    Go(CSt::WaitData);
}

// The valve arm's verdict, at the host's word: its valve is open, so this copy must show it opened by the host's state.
void JudgeValve(uint32_t word) {
    MachineView v;
    void* const c = MachineOfWord(g_word);
    if (!c || !ReadMachine(c, v)) return Invalid("the machine left this client's world");
    Fact("the host's word: valve %s, fuel %.1f; this copy: valve %s, nozzle %s, fuel %.1f", PouringOf(word) ? "open" : "shut",
         AmountOf(word), v.pouring ? "open" : "shut", v.nozzle ? "in a can" : "free", v.gas);
    if (v.pouring != PouringOf(word)) return Fail("the copy's valve is %s, the host's is %s", v.pouring ? "open" : "shut", PouringOf(word) ? "open" : "shut");
    Pass("the client's valve press opened the host's valve and the copy shows it");
}

// The burn arm's verdict, at the host's word: the burn ended and the lane's end-of-burn mark sent the machine's fuel, so the copy
// holds the host's number to the word's tenths; a copy that kept its old fuel is the FAIL. The word is behind the host's state on the
// one ordered stream.
void JudgeBurn(uint32_t word) {
    MachineView v;
    void* const c = MachineOfWord(g_word);
    if (!c || !ReadMachine(c, v)) return Invalid("the machine left this client's world");
    const float host = AmountOf(word);
    Fact("the host's fuel is %.2f; this copy holds %.2f", host, v.gas);
    if (std::fabs(v.gas - host) >= kBurnSame) return Fail("the client's fuel did not rise with the host's burn (%.2f, the host's %.2f)", static_cast<double>(v.gas), static_cast<double>(host));
    Pass("the burn's fuel reached the client's copy");
}

// The fill arm's verdict, at the host's word: the can its pour filled holds the host's fuel here too.
void JudgeFill(uint32_t word) {
    float amount = 0.f;
    if (!Can() || !GC::ReadAmount(Can(), amount)) return Invalid("this client's mirror of the can is gone");
    const float host = AmountOf(word);
    Fact("the host's can holds %.1f; this copy holds %.1f (it held %.1f when first seen)", host, amount, g_canBefore);
    if (std::fabs(g_canBefore - host) < 1.f) return Invalid("the copy already held the host's number before the fill");
    if (std::fabs(amount - host) >= kSameFuel) return Fail("the client's can kept its old fuel (%.1f, the host's %.1f)", amount, host);
    Pass("the can the host's pour filled holds the host's fuel on the client");
}

// The cangate arm: this client's copy is given a number and its record sent to the host as the client's own claim, which the host's
// gate must refuse. The host judges; its verdict reaches this peer as the end word, and its row back as the copy's number.
bool Forge(coop::net::Session& s, void* can, const std::wstring& key, float value) {
    if (!GC::WriteAmount(can, value)) return false;
    const bool sent = coop::prop_save_data::Publish(&s, can, key);
    Fact("the copy's fuel set to %.1f and its record of '%ls' sent to the host (sent=%d)", value, key.c_str(), sent ? 1 : 0);
    return sent;
}

void ForgeRecords(coop::net::Session& s) {
    void* const can = Can();
    float amount = 0.f;
    const std::wstring key = can ? ue_wrap::prop::GetKeyString(can) : std::wstring();
    if (!can || key.empty() || key == L"None" || !GC::ReadAmount(can, amount) || std::fabs(amount - kCanHeld) >= kSameFuel) {
        Late("the can's mirror or the host's record of it (fuel 40) never arrived", kBoundMs);
        return;
    }
    // The record lane holds a record of a prop this peer has parked (a prop in this player's hands or under a drive), so a forge made
    // while the copy is parked never lands and the host's row is not applied back: the forge waits for the park to end.
    if (coop::remote_prop::IsOwnedHere(can)) {
        Late("the can's mirror stayed parked here (held by the lane) and was never forged", kBoundMs);
        return;
    }
    if (!Forge(s, can, key, kForgedLow) || !Forge(s, can, key, kForgedHigh)) return Invalid("a forged record was not sent (the record lane refused it)");
    DM::Send(s, DM::Tag::kCrematorFuel, kForged);
    Go(CSt::WaitData);
}

void JudgeGate(uint32_t word) {
    float amount = 0.f;
    if (!Can() || !GC::ReadAmount(Can(), amount)) return Invalid("this client's mirror of the can is gone");
    const float host = AmountOf(word);
    Fact("the host's can holds %.1f; this copy holds %.1f", host, amount);
    if (std::fabs(amount - host) >= kSameFuel) return Fail("the client's copy kept a forged number (%.1f, the host's %.1f)", amount, host);
    Pass("both forged records were refused and the host's row put this copy back");
}

// A joiner's verdict, at the host's word sent when the joiner was whole: the valve is open, so the copy shows it, carried by
// the connect snapshot (the fuel itself comes with the save, and is 0 here).
void JudgeJoiner(uint32_t word) {
    MachineView v;
    void* const c = MachineOfWord(g_word);
    if (!c || !ReadMachine(c, v)) {
        Late("the joiner's copy of the machine never appeared", kBoundMs);
        return;
    }
    Fact("the host's word: valve %s, nozzle %s; this copy: valve %s, nozzle %s, fuel %.1f", PouringOf(word) ? "open" : "shut",
         NozzleOf(word) ? "in a can" : "free", v.pouring ? "open" : "shut", v.nozzle ? "in a can" : "free", v.gas);
    if (v.pouring != PouringOf(word) || v.nozzle != NozzleOf(word))
        return Fail("the joiner's copy differs from the host's: valve %s (host %s), nozzle %s (host %s)", v.pouring ? "open" : "shut",
                    PouringOf(word) ? "open" : "shut", v.nozzle ? "in a can" : "free", NozzleOf(word) ? "in a can" : "free");
    Pass("the joiner's copy shows the machine's open valve");
}

// The first words of a life: which machine or can the host names, and for the join arm which life this is.
void ReadWords(coop::net::Session& s) {
    if (MarkersSince() < 1) {
        Late("the host never named the machine or the can", kBoundMs * 2);
        return;
    }
    const uint32_t first = MarkerToken(0);
    if (first <= kControlMax || (first & kData)) return Invalid("the host's first word %u names nothing", first);
    switch (CurrentArm()) {
    case Arm::Valve:
        if (!IsKeyWord(first)) return Invalid("the host's first word %u names no machine", first);
        g_word = first;
        if (MarkersSince() < 2) return;
        StartWalk();
        return;
    case Arm::Fill:
    case Arm::CanGate: {
        if (IsKeyWord(first)) return Invalid("the host's first word %u names no can", first);
        g_canEid = first;
        void* const can = Can();
        float amount = 0.f;
        if (!can || !GC::ReadAmount(can, amount)) {
            Late("this client holds no mirror of the can the host named", kBoundMs);
            return;
        }
        g_canBefore = amount;
        if (CurrentArm() == Arm::CanGate) {
            ForgeRecords(s);
            return;
        }
        DM::Send(s, DM::Tag::kCrematorFuel, kCanSeen);
        Fact("holds a mirror of the can (eid %u, fuel %.1f); told the host", g_canEid, amount);
        Go(CSt::WaitData);
        return;
    }
    case Arm::Join:
        if (!IsKeyWord(first)) return Invalid("the host's first word %u names no machine", first);
        g_word = first;
        Go(CSt::WaitJoinWords);
        return;
    case Arm::Burn:
        if (!IsKeyWord(first)) return Invalid("the host's first word %u names no machine", first);
        g_word = first;
        if (!MachineOfWord(g_word)) {
            Late("this client's lane holds no cremator the host's word names", kBoundMs);
            return;
        }
        DM::Send(s, DM::Tag::kCrematorFuel, kCanSeen);
        Fact("holds the machine; told the host");
        Go(CSt::WaitData);
        return;
    case Arm::Off:
        return;
    }
}

}  // namespace

void ClientTick(coop::net::Session& s) {
    void* const me = coop::players::Registry::Get().Local();
    if (!me || !R::IsLive(me)) return;
    if (g_c != CSt::WaitReady && PeerEnded()) return EndedByPeer();
    switch (g_c) {
    case CSt::WaitReady:
        if (!MayStart()) return;
        Fact("in the host's world");
        Go(CSt::WaitWords);
        return;
    case CSt::WaitWords:
        return ReadWords(s);
    case CSt::Walk:
        if (g_walk && g_walk->state.load() == 1) {
            Fact("the walk reached the machine");
            Go(CSt::Press);
            return;
        }
        if (g_walk && g_walk->state.load() == 2) return Invalid("the walk to the machine did not arrive");
        Late("the walk to the machine never ended", kWalkBoundMs);
        return;
    case CSt::Press:
        return PressValve(s, me);
    case CSt::WaitData: {
        // The host's verdict word: the valve arm's second marker after its two, the can arms' after the can's name.
        const uint32_t at = CurrentArm() == Arm::Valve || CurrentArm() == Arm::Burn ? 2u : 1u;
        if (MarkersSince() <= at) {
            Late("the host never said what it holds", kWalkBoundMs + 2 * kBoundMs);
            return;
        }
        const uint32_t word = MarkerToken(at);
        if (!(word & kData)) return Invalid("the host's word %u carries no data", word);
        if (CurrentArm() == Arm::Valve) JudgeValve(word);
        else if (CurrentArm() == Arm::Burn) JudgeBurn(word);
        else if (CurrentArm() == Arm::Fill) JudgeFill(word);
        else JudgeGate(word);
        Go(CSt::Finished);
        return;
    }
    case CSt::WaitJoinWords:
        // The first life: the host says the valve is open (kReady) and this life is done. A later life: the host's data word, sent when
        // this joiner is whole, is what its copy must show.
        if (MarkersSince() < 2) {
            Late("the host never said what the machine holds", kBoundMs * 2);
            return;
        }
        if (MarkerToken(1) == kReady) {
            Fact("the host holds the machine's valve open with no fuel");
            UE_LOGI("[CREMFUEL-DRILL] client join life 1 DONE");
            DM::Send(s, DM::Tag::kCrematorFuel, kLegsDone);
            Go(CSt::Finished);
            return;
        }
        if (!(MarkerToken(1) & kData)) return Invalid("the host's second word %u carries no data", MarkerToken(1));
        JudgeJoiner(MarkerToken(1));
        Go(CSt::Finished);
        return;
    case CSt::Finished:
        return;
    }
}

void ClientOnDisconnect() {
    g_c = CSt::WaitReady;
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_word = g_canEid = 0;
    NewLife();
}

}  // namespace coop::dev::cremator_fuel_drill::detail
