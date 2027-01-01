// coop/dev/radio_haunt_drill.cpp -- see coop/dev/radio_haunt_drill.h.

#include "coop/dev/radio_haunt_drill.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/net_pump.h"
#include "coop/session/rig_verdict.h"
#include "coop/voice/radio_haunt.h"
#include "coop/voice/radio_peers.h"
#include "coop/voice/voice_chat.h"
#include "coop/voice/walkie.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <string>

namespace coop::dev::radio_haunt_drill {
namespace {

namespace RH = coop::voice::radio_haunt;
namespace RP = coop::voice::radio_peers;
namespace RV = coop::rig_verdict;
using RH::Kind;

constexpr ULONGLONG kSettleMs = 15000, kTalkMs = 12000, kRestMs = 2500, kBoundMs = 240000;
constexpr float kCharge = 63.f;

const std::string& Mode() {
    static const std::string mode = coop::config::ResolveEnum(::coop::config_registry::rows::radio_haunt_drill);
    return mode;
}

int       g_step = 0, g_failed = 0;
ULONGLONG g_start = 0, g_at = 0;
uint64_t  g_base = 0;

void Judge(bool ok, const char* step, const std::string& saw = {}) {
    if (!ok) ++g_failed;
    UE_LOGI("radio-haunt-drill: %s %s%s%s", ok ? "ok" : "FAIL", step, saw.empty() ? "" : ": ", saw.c_str());
}

void* Me() { return coop::players::Registry::Get().Local(); }

uint64_t Ghost() { return coop::voice_chat::DrillChannelCounts(coop::voice::kGhostChannel).radioFrames; }

void Next(ULONGLONG wait = 0) {
    ++g_step;
    g_at = ::GetTickCount64() + wait;
    g_base = Ghost();
}

std::string Heard() { return std::to_string(Ghost() - g_base) + " frames"; }

bool Ready() {
    return ue_wrap::engine::TeleportTo(Me(), {-535.f, 310.f, 6665.f}, ue_wrap::FRotator{}) &&   // the base's door
           drill_hand::TakeIntoHandNow(L"walkie_acc", L"prop_scubaTank_C", &kCharge, L"radio_haunt_kept");
}

std::string Say(const RP::State& s) {
    return std::string(s.known ? "known" : "not known") + (s.on ? ", on" : ", off") + (s.tower ? ", the tower works" : ", no tower") +
           ", the loss " + std::to_string(s.loss);
}

bool HostStep() {
    switch (g_step) {
    case 0:
        if (Ready()) Next(kTalkMs);
        return false;
    case 1: {
        const RP::State s = RP::Of(1);
        if (!s.known || !s.on || s.loss >= 0.9f || RH::DrillKept(0) == 0 || RH::DrillKept(1) == 0) return false;
        Judge(s.tower, "the host reads the client's radio", Say(s));
        Judge(RH::DrillSend(Kind::Echo, 0), "an echo of the host is sent");
        Next(kRestMs);
        return false;
    }
    case 2:
        Judge(RH::DrillPlayed(Kind::Echo) == 0, "the host does not hear itself");
        Judge(RH::DrillSend(Kind::Echo, 1), "an echo of the client is sent");
        Next(kRestMs);
        return false;
    case 3:
        if (RH::DrillPlaying()) return false;
        Judge(RH::DrillPlayed(Kind::Echo) == 1, "the host hears it", Heard());
        Judge(RH::DrillSend(Kind::Crackle, -1), "a crackle is sent");
        Next(kRestMs);
        return false;
    case 4:
        if (RH::DrillPlaying()) return false;
        Judge(RH::DrillSend(Kind::Answer, -1), "an answer is sent");
        Next(kRestMs);
        return false;
    case 5:
        if (RH::DrillPlaying()) return false;
        Judge(RH::DrillSend(Kind::Hush, -1), "a hush is sent");
        Next(kRestMs);
        return false;
    default:
        if (RP::EchoAllowed(1)) return false;
        Judge(RH::DrillKept(1) == 0, "the client forbade it: nothing of theirs is kept", std::to_string(RH::DrillKept(1)));
        Judge(RH::DrillKept(0) > 0, "the host's own still is");
        return true;
    }
}

bool Came(Kind kind, const char* step, uint64_t least) {
    if (RH::DrillPlayed(kind) == 0 || RH::DrillPlaying()) return false;
    Judge(RH::DrillPlayed(kind) == 1 && Ghost() - g_base >= least, step, Heard());
    Next();
    return true;
}

bool ClientStep() {
    switch (g_step) {
    case 0:
        if (Ready()) Next();
        return false;
    case 1:
        Came(Kind::Echo, "the client hears the host's old phrase", 40);
        return false;
    case 2:
        Came(Kind::Crackle, "then a crackle", 250);
        return false;
    case 3:
        Judge(RH::DrillPlayed(Kind::Echo) == 1, "but not its own old phrase");
        ++g_step;
        return false;
    case 4:
        Came(Kind::Answer, "then an answer", 40);
        return false;
    case 5:
        if (Came(Kind::Hush, "then the static swells", 500)) {
            Judge(coop::voice_chat::DrillHushed(), "and is gone");
            RP::DrillForbid();
        }
        return false;
    default:
        return true;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    static bool sDone = false;
    if (Mode() == "off" || sDone || !session || !session->running() || !Me()) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (host ? !session->AnyWorldReadyPeer() : !coop::net_pump::HasAnnouncedWorldReady()) return;
    const ULONGLONG now = ::GetTickCount64();
    if (!g_start) {
        g_start = now;
        g_at = now + kSettleMs;
    }
    if (now < g_at) return;
    const bool late = now - g_start > kBoundMs;
    if (!late && !(host ? HostStep() : ClientStep())) return;
    sDone = true;
    // What never came is a failure of the client's: both talk and carry a walkie-talkie by then.
    const bool failed = g_failed > 0 || (late && !host && g_step > 0);
    RV::Say(host ? "radio-haunt-host" : "radio-haunt", failed ? RV::Outcome::Fail : late ? RV::Outcome::Invalid : RV::Outcome::Pass,
            "%d failed, at step %d", g_failed, g_step);
}

}  // namespace coop::dev::radio_haunt_drill
