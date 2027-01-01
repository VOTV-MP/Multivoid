// coop/dev/erie_drill.cpp -- see coop/dev/erie_drill.h. The arm, the log, the verdict, the words and the tick; what the
// arms share of the world, and each group of arms, has its own file (erie_drill_detail.h).
//
// Every verdict is decided by an event: a marker the other peer sent behind the lane's own message (one ordered stream),
// or what stands in this world once that message is here. A bound only says INVALID, and a verdict is said where it is
// decided with nothing after it.

#include "coop/dev/erie_drill.h"

#include "erie_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::erie_drill::detail {

namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;

namespace {

coop::net::Session* g_session = nullptr;
bool g_ended = false, g_started = false, g_isHost = false, g_captured = false;
uint32_t g_markBase = 0;

char Who() { return coop::roster::LocalIsHost() ? 'H' : 'C'; }

std::string Format(const char* fmt, va_list ap) {
    char buf[500];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}

// The verdict said, the other peer told, nothing after it.
void End(RV::Outcome outcome, const std::string& text) {
    RV::Say(kTag, outcome, "%s", text.c_str());
    if (g_session) Say(*g_session, kEnded);
    g_ended = true;
}

uint32_t MarkersSince() { return DM::Count(DM::Tag::kErie) - g_markBase; }
uint32_t MarkerToken(uint32_t k) { return k < MarkersSince() ? DM::TokenAt(DM::Tag::kErie, g_markBase + k) : 0u; }

}  // namespace

Arm CurrentArm() {
    static const Arm arm = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::erie_drill);
        return v == "mirror" ? Arm::Mirror : v == "join" ? Arm::Join : v == "join-drag" ? Arm::JoinDrag : v == "saved" ? Arm::Saved
             : v == "guest-hold" ? Arm::GuestHold : v == "plush-birth" ? Arm::PlushBirth : v == "leave" ? Arm::Leave
             : v == "alone" ? Arm::Alone : v == "measure" ? Arm::Measure : v == "walk" ? Arm::Walk : v == "feed" ? Arm::Feed
             : v == "feed-again" ? Arm::FeedAgain : v == "feed-wrong-hash" ? Arm::FeedWrongHash
             : v == "feed-full" ? Arm::FeedFull : v == "hit" ? Arm::Hit : v == "cut" ? Arm::Cut
             : v == "cut-bare" ? Arm::CutBare : v == "pickup" ? Arm::Pickup : v == "collect" ? Arm::Collect
             : v == "born-parked" ? Arm::BornParked : v == "eat-seen" ? Arm::EatSeen : v == "feed-turn" ? Arm::FeedTurn
             : v == "carry" ? Arm::Carry : v == "evil" ? Arm::Evil : v == "join-eating" ? Arm::JoinEating
             : v == "join-own-save" ? Arm::JoinOwnSave : v == "many" ? Arm::Many : v == "feed-kept" ? Arm::FeedKept
             : v == "feed-kept-full" ? Arm::FeedKeptFull : v == "pickup-throw" ? Arm::PickupThrow
             : v == "pickup-fall" ? Arm::PickupFall : v == "pickup-leave" ? Arm::PickupLeave : Arm::Off;
    }();
    return arm;
}

bool On() { return CurrentArm() != Arm::Off; }

void Fact(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    UE_LOGI("[ERIE-DRILL] [%c] %s", Who(), text.c_str());
}

void Invalid(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    End(RV::Outcome::Invalid, text);
}

void Fail(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    const std::string text = Format(fmt, ap);
    va_end(ap);
    End(RV::Outcome::Fail, text);
}

void Pass(const char* why) { End(RV::Outcome::Pass, why); }

bool Heard(uint32_t word) {
    for (uint32_t k = 0; k < MarkersSince(); ++k)
        if (MarkerToken(k) == word) return true;
    return false;
}

bool DataWord(uint32_t n, uint32_t& out) {
    for (uint32_t k = 0; k < MarkersSince(); ++k) {
        if (!(MarkerToken(k) & kData)) continue;
        if (n-- > 0) continue;
        out = MarkerToken(k) & ~kData;
        return true;
    }
    return false;
}

uint32_t NamedEid() {
    uint32_t eid = 0;
    return DataWord(0, eid) ? eid : 0;
}

void Say(coop::net::Session& s, uint32_t word) {
    if (g_isHost) DM::SendToSlot(s, kSlot, DM::Tag::kErie, word);
    else DM::Send(s, DM::Tag::kErie, word);
}

bool Captured() { return g_captured; }

void Wait::Start() { at = ::GetTickCount64(); }

bool Wait::Late(const char* why, uint64_t boundMs) const {
    if (::GetTickCount64() - at <= boundMs) return false;
    Invalid("%s", why);
    return true;
}

void Tick(coop::net::Session* session) {
    if (!session || !On()) return;
    g_session = session;
    g_isHost = coop::roster::LocalIsHost();
    if (!g_started) {
        g_started = true;
        DM::Enable();
        g_markBase = DM::Count(DM::Tag::kErie);
    }
    if (g_ended) return;
    if (Heard(kEnded)) {
        Fact("the other peer said its verdict -- this one stops");
        g_ended = true;
        return;
    }
    coop::net::Session& s = *session;
    switch (CurrentArm()) {
    case Arm::Mirror:
    case Arm::Join:
    case Arm::JoinDrag:
    case Arm::Saved:      return g_isHost ? LookHostTick(s) : LookClientTick(s);
    case Arm::GuestHold:
    case Arm::PlushBirth: return g_isHost ? BirthHostTick(s) : BirthClientTick(s);
    case Arm::Leave:
    case Arm::Alone:      return g_isHost ? StayHostTick(s) : StayClientTick(s);
    case Arm::Measure:    return g_isHost ? MeasureHostTick(s) : MeasureClientTick(s);
    case Arm::Walk:       return g_isHost ? WalkHostTick(s) : WalkClientTick(s);
    case Arm::Feed:
    case Arm::FeedAgain:
    case Arm::FeedWrongHash:
    case Arm::FeedFull:
    case Arm::Hit:
    case Arm::Cut:
    case Arm::CutBare:
    case Arm::Collect:
    case Arm::FeedKept:
    case Arm::FeedKeptFull: return g_isHost ? ActsHostTick(s) : ActsClientTick(s);
    case Arm::Pickup:
    case Arm::PickupThrow:
    case Arm::PickupFall:
    case Arm::PickupLeave: return g_isHost ? LiftHostTick(s) : LiftClientTick(s);
    case Arm::BornParked: return g_isHost ? BornHostTick(s) : BornClientTick(s);
    case Arm::EatSeen:
    case Arm::JoinEating: return g_isHost ? MealHostTick(s) : MealClientTick(s);
    case Arm::FeedTurn:   return g_isHost ? TurnHostTick(s) : TurnClientTick(s);
    case Arm::Carry:      return g_isHost ? CarryHostTick(s) : CarryClientTick(s);
    case Arm::Evil:       return g_isHost ? EvilHostTick(s) : EvilClientTick(s);
    case Arm::JoinOwnSave: return g_isHost ? SaveHostTick(s) : SaveClientTick(s);
    case Arm::Many:       return g_isHost ? ManyHostTick(s) : ManyClientTick(s);
    case Arm::Off:        return;
    }
}

void NoteCaptured(int slot) {
    if (slot == kSlot) g_captured = true;
}

}  // namespace coop::dev::erie_drill::detail

namespace coop::dev::erie_drill {

void Tick(coop::net::Session* session) { detail::Tick(session); }

void NoteCaptured(int peerSlot) {
    if (detail::On()) detail::NoteCaptured(peerSlot);
}

// Each arm is one life: a session's end starts none over (the leave arm's host judges after its last guest is gone).
void OnDisconnect() {
    if (!detail::On()) return;
    detail::MeasureOnDisconnect();
    detail::ActsOnDisconnect();
    detail::LiftOnDisconnect();
    detail::TurnOnDisconnect();
}

}  // namespace coop::dev::erie_drill
