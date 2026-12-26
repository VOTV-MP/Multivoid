// coop/dev/walkie_pair_drill.cpp -- see coop/dev/walkie_pair_drill.h.

#include "coop/dev/walkie_pair_drill.h"

#include "voice_engine_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/dev/walkie_drill.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/voice/voice_chat.h"
#include "coop/voice/walkie.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/radio_tower.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <cmath>
#include <string>

namespace coop::dev::walkie_pair_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace VC = coop::voice_chat;
namespace WK = coop::voice::walkie;
namespace VED = coop::dev::voice_engine_drill::detail;

constexpr const char*  kTag = "walkie-pair";
constexpr double       kApartCm = 1500.0;       // past where a speaker counts as beside the listener
constexpr double       kBesideCm = 500.0;       // well within it
constexpr unsigned     kFrames = 50;            // a second of the host's voice judges a leg
constexpr ULONGLONG    kBoundMs = 240000;       // INVALID past it

enum class Step { Wait, Bare, Take, Far, Off, On, Walk, Beside, Done };
Step                    g_step = Step::Wait;
ULONGLONG               g_start = 0;
bool                    g_based = false, g_walking = false;
coop::voice::SlotCounts g_base;

const std::string& Mode() {
    static const std::string mode = coop::config::ResolveEnum(::coop::config_registry::rows::walkie_pair_drill);
    return mode;
}

void End(RV::Outcome how, const char* why) {
    RV::Say(kTag, how, "%s", why);
    VED::WalkReset();
    g_step = Step::Done;
}

bool Take() { return drill_hand::TakeIntoHandNow(L"walkie", L"prop_C", nullptr, L"walkie_pair_key"); }

// The host's voice since this leg began, every frame in the wanted mode; true once a second of it is in.
bool Heard(bool onAir, bool radio, const char* leg) {
    if (WK::OnAir() != onAir) return false;   // this player's own walkie-talkie is not read yet
    const coop::voice::SlotCounts c = VC::DrillCountsOf(0);
    if (!g_based) {
        g_base = c;
        g_based = true;
        return false;
    }
    const unsigned long long asRadio = c.radioFrames - g_base.radioFrames, asVoice = c.otherFrames - g_base.otherFrames;
    if ((radio ? asVoice : asRadio) > 0) {
        End(RV::Outcome::Fail, leg);
        return false;
    }
    if ((radio ? asRadio : asVoice) < kFrames) return false;
    UE_LOGI("walkie-pair-drill: ok %s (%llu frames by radio, %llu as a voice)", leg, asRadio, asVoice);
    g_based = false;
    return true;
}

// How far the host stands, or -1 while it does not read.
double HostCm() {
    void* const self = coop::players::Registry::Get().Local();
    coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
    ue_wrap::FVector me{}, at{};
    if (!self || !host || !host->GetActor() || !ue_wrap::engine::TryGetActorLocation(self, me) ||
        !ue_wrap::engine::TryGetActorLocation(host->GetActor(), at))
        return -1;
    return std::hypot(at.X - me.X, at.Y - me.Y, at.Z - me.Z);
}

void Walk() {
    void* const self = coop::players::Registry::Get().Local();
    coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
    if (!self || !host || !host->GetActor()) return;
    ue_wrap::FVector at{};
    if (!g_walking) {
        if (!ue_wrap::engine::TryGetActorLocation(host->GetActor(), at)) return;
        VED::WalkStart(at);
        g_walking = true;
        return;
    }
    // The host's own body stands on the goal, so the walk is over when the client is beside it.
    const double cm = HostCm();
    if (cm >= 0 && cm < kBesideCm) {
        VED::WalkReset();
        g_step = Step::Beside;
    } else if (VED::WalkState() == 2) {
        End(RV::Outcome::Invalid, "the walk to the host failed");
    }
}

void ClientTick() {
    switch (g_step) {
    case Step::Bare:
        if (Heard(false, false, "with no walkie-talkie the host is a plain voice")) g_step = Step::Take;
        return;
    case Step::Take:
        if (HostCm() <= kApartCm) {
            End(RV::Outcome::Invalid, "the client must start away from the host");
            return;
        }
        if (Take()) g_step = Step::Far;
        return;
    case Step::Far:
        if (Heard(true, true, "with one, away from the host, the radio") && walkie_drill::PressHandRmb()) g_step = Step::Off;
        return;
    case Step::Off:
        if (Heard(false, false, "switched off there, a plain voice") && walkie_drill::PressHandRmb()) g_step = Step::On;
        return;
    case Step::On:
        if (Heard(true, true, "switched on again, the radio")) g_step = Step::Walk;
        return;
    case Step::Walk:
        Walk();
        return;
    case Step::Beside:
        if (Heard(true, false, "beside the host, a plain voice"))
            End(RV::Outcome::Pass, "the host was heard with no key held, by radio only from afar and with a walkie-talkie on");
        return;
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (Mode() == "off" || g_step == Step::Done || !session || !session->running() || !session->connected()) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (g_step == Step::Wait) {
        if (host ? !session->AnyWorldReadyPeer() : !coop::net_pump::HasAnnouncedWorldReady()) return;
        if (!coop::players::Registry::Get().Local() || !VC::Enabled()) return;
        if (host) {
            void* const tower = ue_wrap::radio_tower::Instance();
            if (tower) ue_wrap::radio_tower::SetBroken(tower, false, false);
            if (!Take()) return;
            UE_LOGI("walkie-pair-drill: the host speaks through a walkie-talkie");
            g_step = Step::Done;
            return;
        }
        g_start = ::GetTickCount64();
        g_step = Step::Bare;
    }
    if (::GetTickCount64() - g_start > kBoundMs) {
        End(RV::Outcome::Invalid, "a step never came");
        return;
    }
    ClientTick();
}

void OnDisconnect() {
    if (Mode() == "off") return;
    VED::WalkReset();
    g_step = Step::Wait;
    g_based = g_walking = false;
}

}  // namespace coop::dev::walkie_pair_drill
