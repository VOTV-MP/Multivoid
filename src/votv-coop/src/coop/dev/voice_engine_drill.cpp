// coop/dev/voice_engine_drill.cpp -- see coop/dev/voice_engine_drill.h. The entry, the peers' roles and the verdict's one voice.

#include "coop/dev/voice_engine_drill.h"

#include "voice_engine_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster.h"
#include "coop/session/rig_verdict.h"
#include "coop/voice/voice_chat.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/world/profile.h"

#include <chrono>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace coop::dev::voice_engine_drill {
namespace detail {
namespace {

bool g_over = false;

std::string Tag() { return std::string("voice-engine-") + ArmName(); }

}  // namespace

Arm ArmOf() {
    static const Arm a = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::voice_engine_drill);
        return v == "near" ? Arm::Near : v == "latency" ? Arm::Latency : v == "far" ? Arm::Far : v == "return" ? Arm::Return
             : v == "mute" ? Arm::Mute : v == "switch" ? Arm::Switch : v == "camcorder" ? Arm::Camcorder
             : v == "radio_indoor" ? Arm::RadioIndoor : v == "echo" ? Arm::Echo
             : v == "walls" ? Arm::Walls : v == "walls_probe" ? Arm::WallsProbe
             : v == "radio" ? Arm::Radio : v == "radio_far" ? Arm::RadioFar : v == "radio_jam" ? Arm::RadioJam
             : v == "jam_ends" ? Arm::JamEnds : v == "jam_proximity" ? Arm::JamProximity : v == "host_radio" ? Arm::HostRadio
             : v == "jam_notice" ? Arm::JamNotice : v == "radio_away" ? Arm::RadioAway : Arm::Off;
    }();
    return a;
}

const char* ArmName() {
    switch (ArmOf()) {
    case Arm::Near:      return "near";
    case Arm::Latency:   return "latency";
    case Arm::Far:       return "far";
    case Arm::Return:    return "return";
    case Arm::Mute:      return "mute";
    case Arm::Switch:    return "switch";
    case Arm::Camcorder: return "camcorder";
    case Arm::RadioIndoor:  return "radio_indoor";
    case Arm::Echo:         return "echo";
    case Arm::Walls:        return "walls";
    case Arm::WallsProbe:   return "walls_probe";
    case Arm::Radio:        return "radio";
    case Arm::RadioFar:     return "radio_far";
    case Arm::RadioJam:     return "radio_jam";
    case Arm::JamEnds:      return "jam_ends";
    case Arm::JamProximity: return "jam_proximity";
    case Arm::HostRadio:    return "host_radio";
    case Arm::JamNotice:    return "jam_notice";
    case Arm::RadioAway:    return "radio_away";
    default:             return "off";
    }
}

float ToneHz() {
    static const float hz = static_cast<float>(coop::config::ResolveInt(::coop::config_registry::rows::voice_engine_tone_hz));
    return hz;
}

bool MasterFull(std::string& why) {
    float share = 1.f;
    if (!ue_wrap::profile::ReadSettingsMasterVolume(share)) why = "the game's Master volume did not read";
    else if (share < 1.f) why = "the game's Master volume is not full on this PC, so the gains cannot be judged";
    else return true;
    return false;
}

namespace {
constexpr coop::dev::drill_marker::Tag kToneTag = coop::dev::drill_marker::Tag::kVoiceTone;
bool g_toneInit = false;
bool g_toneSent = false;
bool g_toneWaitSaid = false;
}  // namespace

void ToneInit() {
    if (g_toneInit) return;
    g_toneInit = true;
    coop::dev::drill_marker::Enable();
}

void ToneSend(coop::net::Session& session) {
    if (!g_toneSent) g_toneSent = coop::dev::drill_marker::Send(session, kToneTag, static_cast<uint32_t>(ToneHz()));
}

bool ToneAgreed() {
    namespace DM = coop::dev::drill_marker;
    if (DM::Count(kToneTag) == 0) {
        if (!g_toneWaitSaid) {
            g_toneWaitSaid = true;
            Info("waiting for the speaker's tone before judging anything");
        }
        return false;
    }
    const uint32_t theirs = DM::Last(kToneTag), mine = static_cast<uint32_t>(ToneHz());
    if (theirs == mine) return true;
    Invalid("the host listens at %u Hz, the speaker sends %u Hz", mine, theirs);
    return false;
}

void ToneReset() {
    g_toneSent = false;
    g_toneWaitSaid = false;
}

// The clock voice_engine_play stamps a spurt's first frame with (std::chrono::steady_clock), so the two subtract.
double NowMs() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

void Info(const char* fmt, ...) {
    char buf[600];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[VOICE-ENGINE-DRILL] %s", buf);
}

namespace {
void Say(coop::rig_verdict::Outcome outcome, const char* fmt, va_list ap) {
    if (g_over) return;
    g_over = true;
    char buf[380];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    coop::rig_verdict::Say(Tag().c_str(), outcome, "%s", buf);
    if (coop::roster::LocalIsHost()) Restore();
}
}  // namespace

void Pass(const char* fmt, ...) { va_list ap; va_start(ap, fmt); Say(coop::rig_verdict::Outcome::Pass, fmt, ap); va_end(ap); }
void Fail(const char* fmt, ...) { va_list ap; va_start(ap, fmt); Say(coop::rig_verdict::Outcome::Fail, fmt, ap); va_end(ap); }
void Invalid(const char* fmt, ...) { va_list ap; va_start(ap, fmt); Say(coop::rig_verdict::Outcome::Invalid, fmt, ap); va_end(ap); }

bool Over() { return g_over; }
void Rearm() { g_over = false; }

}  // namespace detail

namespace {

bool g_bystanderMuted = false;
bool g_speakerSaid = false;
bool g_masterRead = false;

}  // namespace

void Tick(coop::net::Session* session) {
    if (detail::ArmOf() == detail::Arm::Off) return;
    // walls_probe is a host alone: it asks for no connected peer and no speaker.
    if (detail::ArmOf() == detail::Arm::WallsProbe) {
        if (session && session->running() && coop::roster::LocalIsHost() && !detail::Over()) detail::WallsProbeTick();
        return;
    }
    // Before the session is up: a marker that arrives first is not lost.
    if (detail::IsRadioArm()) detail::RadioInit();
    else detail::ToneInit();
    if (!session || !session->connected() || detail::Over()) return;
    if (!g_masterRead && coop::voice_chat::Enabled() && coop::voice_chat::ThroughGame() && coop::players::Registry::Get().Local()) {
        g_masterRead = true;
        std::string why;
        const bool gain = !detail::IsRadioArm() || detail::ArmOf() == detail::Arm::Radio || detail::ArmOf() == detail::Arm::RadioFar;
        if (gain && !detail::MasterFull(why)) return detail::Invalid("%s", why.c_str());
    }
    if (coop::roster::LocalIsHost()) {
        if (detail::IsRadioArm()) detail::RadioHostTick(*session);
        else if (detail::ArmOf() == detail::Arm::RadioIndoor) detail::IndoorHostTick(*session);
        else if (detail::ArmOf() == detail::Arm::Walls) detail::WallsHostTick();
        else detail::HostTick(*session);
        return;
    }
    // The clients: the speaker's tone is voice chat's own (the rows set on its peer); a bystander speaks nothing. In
    // radio_away there is no bystander: every client speaks and counts.
    const uint8_t me = coop::players::Registry::Get().LocalPeerId();
    if (me == detail::kSpeakerSlot || detail::ArmOf() == detail::Arm::RadioAway) {
        if (!g_speakerSaid) {
            g_speakerSaid = true;
            detail::Info("speaker (slot %u): the test tone goes through the capture's own path", static_cast<unsigned>(me));
        }
        if (detail::IsRadioArm()) detail::RadioClientTick(*session);
        else detail::ToneSend(*session);
    } else if (!g_bystanderMuted && coop::voice_chat::Enabled()) {
        g_bystanderMuted = true;
        coop::voice_chat::SetMuted(true);
        detail::Info("bystander (slot %u): microphone muted", static_cast<unsigned>(me));
    }
}

void OnDisconnect() {
    g_masterRead = false;
    detail::HostReset();
    detail::WalkReset();
    detail::PlanReset();
    detail::CamcorderReset();
    detail::ToneReset();
    detail::RadioReset();
    detail::IndoorReset();
    detail::WallsReset();
    detail::Rearm();
    g_bystanderMuted = false;
    g_speakerSaid = false;
}

}  // namespace coop::dev::voice_engine_drill
