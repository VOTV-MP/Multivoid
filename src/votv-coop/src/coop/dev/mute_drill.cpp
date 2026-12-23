// coop/dev/mute_drill.cpp -- the mute drill's runner: the role and script of this process, the markers between the
// peers and the run's ending. The scripts are mute_drill_host.cpp and mute_drill_players.cpp, the screen instruments
// mute_drill_screen.cpp. See coop/dev/mute_drill.h.

#include "coop/dev/mute_drill.h"

#include "mute_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <string>
#include <string_view>

namespace coop::dev::mute_drill {
namespace detail {

namespace RV = coop::rig_verdict;
namespace DM = coop::dev::drill_marker;

State g;

namespace {

constexpr uint32_t kByeBoundMs = 5000;    // the clients' answer to the End, before the verdict is said without it
constexpr uint32_t kBeatMs = 20000;       // a waiting step says so, so the rig reads the drill as alive

struct Ending {
    bool on = false;
    bool said = false;
    RV::Outcome how = RV::Outcome::Invalid;
    std::string why;
    uint64_t at = 0;
};
Ending g_end;
uint32_t g_read = 0;   // the markers consumed

uint32_t Token(Code code, uint16_t arg) {
    return (static_cast<uint32_t>(g.role) << 24) | (static_cast<uint32_t>(code) << 16) | arg;
}

void OnFromClient(Role from, Code code, uint16_t arg) {
    const int i = static_cast<int>(from);
    switch (code) {
    case Code::Ready:
        g.ready[i] = true;
        if (from == Role::A) {
            g.aLife = arg;
            g.done[i] = 0;
            g.denied = false;
        }
        break;
    case Code::Done:
        g.done[i] = static_cast<uint16_t>(g.done[i] | (1u << arg));
        break;
    case Code::Denied:
        g.denied = true;
        break;
    case Code::Fail:
    case Code::Invalid: {
        const std::string why = std::string(from == Role::A ? "A: " : "B: ") + WhyText(static_cast<Why>(arg));
        HostEnd(code == Code::Fail ? RV::Outcome::Fail : RV::Outcome::Invalid, why);
        break;
    }
    default:
        break;
    }
}

void Drain() {
    for (const uint32_t count = DM::Count(DM::Tag::kMute); g_read < count; ++g_read) {
        const uint32_t token = DM::TokenAt(DM::Tag::kMute, g_read);
        const Role from = static_cast<Role>((token >> 24) & 0xFF);
        const Code code = static_cast<Code>((token >> 16) & 0xFF);
        const uint16_t arg = static_cast<uint16_t>(token & 0xFFFF);
        if (g.role == Role::Host) {
            if (from == Role::A || from == Role::B) OnFromClient(from, code, arg);
        } else if (from == Role::Host) {
            if (code == Code::Go) g.go = static_cast<uint16_t>(g.go | (1u << arg));
            if (code == Code::End) {
                g.stopped = true;
                ResetScreens();
                PeerRestore();
                Send(Code::Done, Bye);
                UE_LOGI("mute_drill: %s the host ended the run", g.role == Role::A ? "A" : "B");
            }
        }
    }
}

// The verdict is said once every seated client has answered the End, or after the bound.
void SayEnd() {
    if (!g_end.on || g_end.said) return;
    bool waiting = false;
    for (int slot = kSlotA; slot <= kSlotB; ++slot)
        if (coop::roster_ledger::Get(slot).occupied() && !(g.done[slot] & (1u << Bye))) waiting = true;
    if (waiting && ::GetTickCount64() - g_end.at < kByeBoundMs) return;
    g_end.said = true;
    RV::Say(kTag, g_end.how, "%s", g_end.why.c_str());
}

}  // namespace

const char* WhyText(Why why) {
    switch (why) {
    case Why::None:         return "no reason";
    case Why::Timeout:      return "a step of this client ran out of time (its log names it)";
    case Why::Seconds:      return "the mute notice names another time left";
    case Why::Reason:       return "the mute notice does not carry the reason";
    case Why::VoiceLine:    return "the own voice line did not read that nobody hears a muted player";
    case Why::ToastMissing: return "the plate denial was never said";
    case Why::ToastTwice:   return "the plate denial was said more than once";
    case Why::NotDenied:    return "the client does not read itself denied hiding its plate";
    case Why::HeadMissing:  return "the Nameplates head does not stand while hiding is denied";
    case Why::HeadStands:   return "the Nameplates head still stands after the permission came back";
    case Why::LateRow:      return "the late joiner's row of A does not say muted";
    case Why::LatePlate:    return "the late joiner does not draw A's plate";
    case Why::NoFrames:     return "no voice frame of an unmuted player arrived";
    case Why::FramesLost:   return "part of a voice burst was lost";
    case Why::CheckMissing: return "the page does not offer Mute for everyone where it should";
    case Why::CheckShown:   return "the page offers Mute for everyone on a card it should not";
    case Why::CardWord:     return "the card of a muted player does not read muted on this server";
    case Why::Screen:       return "a screen of this client could not be driven (its log names it)";
    case Why::MuteRefused:  return "the mute command of a client that holds the right was refused";
    case Why::PlateStays:   return "the late joiner still draws A's plate after the permission came back";
    }
    return "?";
}

void Send(Code code, uint16_t arg) {
    if (g.session) DM::Send(*g.session, DM::Tag::kMute, Token(code, arg));
}

void SendTo(int slot, Code code, uint16_t arg) {
    if (g.session) DM::SendToSlot(*g.session, slot, DM::Tag::kMute, Token(code, arg));
}

void Announce(Leg leg) {
    for (int slot = kSlotA; slot <= kSlotB; ++slot)
        if (coop::roster_ledger::Get(slot).occupied()) SendTo(slot, Code::Go, leg);
}

void Done(Leg leg) { Send(Code::Done, leg); }
bool Went(Leg leg) { return (g.go & (1u << leg)) != 0; }
bool Finished(Role who, Leg leg) { return (g.done[static_cast<int>(who)] & (1u << leg)) != 0; }

void HostEnd(RV::Outcome how, const std::string& why) {
    if (g_end.on) return;
    g_end.on = true;
    g_end.how = how;
    g_end.why = why;
    g_end.at = ::GetTickCount64();
    ResetScreens();
    HostRestore();
    UE_LOGI("mute_drill: H decided %s: %s",
            how == RV::Outcome::Pass ? "PASS" : how == RV::Outcome::Fail ? "FAIL" : "INVALID", why.c_str());
    for (int slot = kSlotA; slot <= kSlotB; ++slot)
        if (coop::roster_ledger::Get(slot).occupied()) SendTo(slot, Code::End, 0);
}

bool Fail(const std::string& why) {
    HostEnd(RV::Outcome::Fail, why);
    return false;
}

bool Invalid(const std::string& why) {
    HostEnd(RV::Outcome::Invalid, why);
    return false;
}

namespace {

bool PeerStop(Code code, const char* word, Why why, const std::string& measured) {
    if (g.stopped) return false;
    g.stopped = true;
    UE_LOGI("mute_drill: %s %s: %s (%s)", g.role == Role::A ? "A" : "B", word, WhyText(why), measured.c_str());
    Send(code, static_cast<uint16_t>(why));
    return false;
}

}  // namespace

bool PeerFail(Why why, const std::string& measured) { return PeerStop(Code::Fail, "found wrong", why, measured); }
bool PeerInvalid(Why why, const std::string& measured) { return PeerStop(Code::Invalid, "cannot measure", why, measured); }

bool ScreenInvalid(const std::string& why) {
    UE_LOGW("mute_drill: %s", why.c_str());
    if (g.role == Role::Host) return Invalid(why);
    return PeerInvalid(Why::Screen, why);
}

}  // namespace detail

using namespace detail;

namespace {

enum class Mode { Off, On, Picture };

std::atomic<bool> g_hosting{false};
std::atomic<bool> g_joined{false};
Mode     g_mode = Mode::Off;
Script   g_script;
size_t   g_at = 0;
uint64_t g_stepAt = 0;
uint64_t g_beatAt = 0;

void ReadConfig() {
    const std::string v = coop::config::ResolveEnum(coop::config_registry::rows::mute_drill);
    g_mode = v == "on" ? Mode::On : v == "picture" ? Mode::Picture : Mode::Off;
    if (g_mode == Mode::Off) return;
    g.red = coop::config::ResolveEnum(coop::config_registry::rows::mute_drill_red) != "off";
    g.life = coop::config::ResolveEnum(coop::config_registry::rows::mute_drill_life) == "2" ? 2 : 1;
    DM::Enable();
}

// The host once its session is up, a client once its join is over and its slot says which of the two it is.
void Choose() {
    if (g.role != Role::None) return;
    if (g_hosting.load()) {
        g.role = Role::Host;
        g_script = g_mode == Mode::Picture ? HostPictureScript() : HostScript();
    } else if (g_joined.load()) {
        const int slot = coop::players::Registry::Get().LocalPeerId();
        if (slot != kSlotA && slot != kSlotB) return;
        g.role = slot == kSlotA ? Role::A : Role::B;
        g_script = PlayerScript(g.role, g.life, g_mode == Mode::Picture);
    } else {
        return;
    }
    g_stepAt = g_beatAt = ::GetTickCount64();
    UE_LOGI("mute_drill: %s starts its %zu steps (life %d%s)", g.role == Role::Host ? "H" : g.role == Role::A ? "A" : "B",
            g_script.count, g.life, g.red ? ", red" : "");
}

void RunStep() {
    const char* const who = g.role == Role::Host ? "H" : g.role == Role::A ? "A" : "B";
    const Step& s = g_script.steps[g_at];
    const uint64_t now = ::GetTickCount64();
    if (now - g_stepAt > s.boundMs) {
        const std::string what = std::string("waited for ") + s.waits;
        if (g.role == Role::Host) Invalid(what);
        else PeerInvalid(Why::Timeout, what);
        return;
    }
    if (now - g_beatAt > kBeatMs) {
        g_beatAt = now;
        UE_LOGI("mute_drill: %s still waits for %s", who, s.waits);
    }
    if (!s.run()) return;
    ++g_at;
    g.sub = 0;
    g_stepAt = g_beatAt = now;
    ResetScreens();
}

}  // namespace

void OnMilestone(const char* milestone) {
    const std::string_view m(milestone);
    if (m == "hosting") g_hosting.store(true);
    if (m == "joined") g_joined.store(true);
}

void Install() {
    ReadConfig();
    // The rig seeds A's ini afresh before its second life, so the first life's choice is gone: written again here,
    // before any session, for the Join to carry. PeerRestore returns it.
    if (g_mode == Mode::On && g.life == 2) coop::config::SetValue(coop::config_registry::rows::nameplate, "0");
}

void Tick(coop::net::Session* session) {
    if (g_mode == Mode::Off || !session) return;
    g.session = session;
    Choose();
    if (g.role == Role::None) return;
    Drain();
    if (g.role == Role::Host) {
        SayEnd();
        if (g_end.on) return;
    } else if (g.stopped) {
        return;
    }
    if (g_at < g_script.count) RunStep();
}

}  // namespace coop::dev::mute_drill
