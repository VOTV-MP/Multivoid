// coop/dev/walkie_pair_drill.cpp -- see coop/dev/walkie_pair_drill.h.

#include "coop/dev/walkie_pair_drill.h"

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
#include "ue_wrap/world/border_fence.h"

#include <windows.h>

#include <cmath>
#include <string>

namespace coop::dev::walkie_pair_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace VC = coop::voice_chat;
namespace WK = coop::voice::walkie;

constexpr const char*  kTag = "walkie-pair";
constexpr double       kApartCm = 1500.0;       // past where a speaker counts as beside the listener
constexpr float        kOverGroundCm = 25000.0f;
constexpr unsigned     kFrames = 50;            // a second of the host's voice judges a leg
constexpr int          kHeldFrames = 50 * 600;  // the key the host then holds: ten minutes
constexpr ULONGLONG    kSilentMs = 2000;        // on the air with no key held, the host must send nothing for this long
constexpr ULONGLONG    kBoundMs = 120000;       // INVALID past it

enum class Step { Wait, HostSilent, Bare, Take, Far, Off, On, Halfway, Past, Beside, Done };
Step                    g_step = Step::Wait;
ULONGLONG               g_start = 0;
bool                    g_based = false;
coop::voice::ChannelCounts g_base;

const std::string& Mode() {
    static const std::string mode = coop::config::ResolveEnum(::coop::config_registry::rows::walkie_pair_drill);
    return mode;
}

void End(RV::Outcome how, const char* why) {
    RV::Say(kTag, how, "%s", why);
    g_step = Step::Done;
}

bool Take() { return drill_hand::TakeIntoHandNow(L"walkie", L"prop_C", nullptr, L"walkie_pair_key"); }

// The host's voice since this leg began, every frame in the wanted mode; true once a second of it is in.
bool Heard(bool onAir, bool radio, const char* leg) {
    if (WK::OnAir() != onAir) return false;   // this player's own walkie-talkie is not read yet
    const coop::voice::ChannelCounts c = VC::DrillCountsOf(0);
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

// `pace`: the player's own clock. A fall at the full one ends in a landing that knocks the walkie-talkie out of the hand.
bool Put(const ue_wrap::FVector& at, float pace) {
    void* const self = coop::players::Registry::Get().Local();
    return self && ue_wrap::engine::SetCustomTimeDilation(self, pace) && ue_wrap::engine::TeleportTo(self, at, ue_wrap::FRotator{});
}

// Onto the line from the tower to the fence's far side in X, `part` of the way, high over the ground, all but hanging there.
bool PutOnWay(float part) {
    void* const tower = ue_wrap::radio_tower::Instance();
    ue_wrap::FVector at{};
    ue_wrap::border_fence::Rect fence;
    if (!tower || !ue_wrap::engine::TryGetActorLocation(tower, at) || !ue_wrap::border_fence::Read(fence)) return false;
    return Put({at.X + part * (fence.maxX - at.X), at.Y, at.Z + kOverGroundCm}, 0.01f);
}

bool PutBesideHost() {
    coop::RemotePlayer* const host = coop::players::Registry::Get().Puppet(0);
    ue_wrap::FVector at{};
    return host && host->GetActor() && ue_wrap::engine::TryGetActorLocation(host->GetActor(), at) && Put({at.X + 200.f, at.Y, at.Z + 50.f}, 1.f);
}

// The leg's second is in: whether the host's voice lost what the place costs.
bool Lost(double least, double most, const char* leg) {
    const double loss = VC::DrillRadioLoss(0);
    if (loss < least || loss > most) {
        UE_LOGW("walkie-pair-drill: %s: the loss reads %.3f, wanted %.2f to %.2f", leg, loss, least, most);
        End(RV::Outcome::Fail, leg);
        return false;
    }
    UE_LOGI("walkie-pair-drill: ok %s: the loss reads %.3f", leg, loss);
    return true;
}

// On the air in push-to-talk the microphone stays shut until a talk key is held; then the host holds one for the client's legs.
void HostTick() {
    if (!WK::OnAir()) return;
    if (VC::LocalHudIcon() != VC::VoiceIcon::None) {
        End(RV::Outcome::Fail, "the host's walkie-talkie sends with no key held");
        return;
    }
    const ULONGLONG now = ::GetTickCount64();
    if (!g_start) g_start = now;
    if (now - g_start < kSilentMs) return;
    UE_LOGI("walkie-pair-drill: ok on the air with no key held the host sends nothing; it holds the talk key now");
    VC::DrillBurst(kHeldFrames, coop::voice::Burst::Talk);
    g_step = Step::Done;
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
        if (Heard(true, true, "switched on again, the radio") && PutOnWay(0.5f)) g_step = Step::Halfway;
        return;
    case Step::Halfway:
        if (Heard(true, true, "halfway to the fence, the radio") && Lost(0.45, 0.55, "halfway, half of the way's loss") && PutOnWay(1.05f))
            g_step = Step::Past;
        return;
    case Step::Past:
        if (Heard(true, true, "past the fence, the radio") && Lost(1.0, 1.0, "past the fence, nothing but static") && PutBesideHost())
            g_step = Step::Beside;
        return;
    case Step::Beside:
        if (HostCm() > kApartCm) return;
        if (Heard(true, false, "beside the host, a plain voice"))
            End(RV::Outcome::Pass, "the host was heard while it held the talk key, by radio only from afar and with a walkie-talkie on, fainter with the way");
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
            // The client is put from place to place, and the game takes a view that jumps through a wall for a clip.
            coop::config::SetValue(::coop::config_registry::rows::world_backrooms, "0");
            if (!Take()) return;
            g_step = Step::HostSilent;
            return;
        }
        g_start = ::GetTickCount64();
        g_step = Step::Bare;
    }
    if (host) {
        HostTick();
        return;
    }
    if (::GetTickCount64() - g_start > kBoundMs) {
        End(RV::Outcome::Invalid, "a step never came");
        return;
    }
    ClientTick();
}

void OnDisconnect() {
    if (Mode() == "off") return;
    g_step = Step::Wait;
    g_start = 0;
    g_based = false;
}

}  // namespace coop::dev::walkie_pair_drill
