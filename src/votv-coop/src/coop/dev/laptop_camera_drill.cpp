// coop/dev/laptop_camera_drill.cpp -- see coop/dev/laptop_camera_drill.h. The host's script: the run, its waits and its
// one verdict, the words to and from the guests. The steps are laptop_camera_drill_steps.cpp, the guests' half
// laptop_camera_drill_guest.cpp, the reads and the calls laptop_camera_drill_world.cpp.

#include "coop/dev/laptop_camera_drill.h"

#include "laptop_camera_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_waits.h"
#include "coop/interactables/laptop_camera.h"
#include "coop/moderation/mute.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/security_camera.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>

namespace coop::dev::laptop_camera_drill {
namespace host {

Run g;
coop::net::Session* g_session = nullptr;

namespace {

namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace LC = coop::laptop_camera;
namespace M  = coop::moderation;
using detail::Word;

constexpr const char* kTag = "camera";
coop::dev::DrillWaits g_waits{"LAPTOP-CAMERA-DRILL"};

bool Ready() { return !g.c[1].pending && !g.c[2].pending; }

// The run's one verdict, and the word that ends the guests.
void End(RV::Outcome o, const char* fmt, ...) {
    if (g.ended) return;
    char text[400] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    Unmute();
    detail::CancelVisit(g.visit);
    RV::Say(kTag, o, "%s", text);
    detail::Say(*g_session, Word::Ended, 0);
    g.ended = true;
}

// The guests' words taken in.
void Read() {
    while (g.read < DM::Count(DM::Tag::kCamera)) {
        const uint32_t token = DM::TokenAt(DM::Tag::kCamera, g.read++);
        const Word word = static_cast<Word>(token >> 24);
        const int slot = static_cast<int>((token >> 16) & 0xFFu);
        const uint16_t value = static_cast<uint16_t>(token);
        if (slot < 1 || slot > 2) continue;
        Reported& c = g.c[slot];
        if (c.giving) {
            if (word == Word::Done && (value & detail::kAbandoned)) {
                c.giving = false;
                c.pending = 0;
            }
            continue;
        }
        switch (word) {
        case Word::Reds: c.redsIn = true; c.reds = value; break;
        case Word::Done: c.flags |= value; if (c.pending) --c.pending; break;
        case Word::Light: c.light = value; break;
        case Word::Aim: c.aim = value; break;
        case Word::Name: c.name = value; break;
        case Word::Screen: c.screen = value; break;
        case Word::Shown: c.shown = value; break;
        case Word::KerfurKey: c.kerfurKey = value; break;
        case Word::Lamp: c.lamp = value != 0; break;
        default: break;
        }
    }
}

bool NeedsBoth(Step step) {
    return step != Step::Solo && step != Step::Join && step != Step::Loading && step != Step::Rejoin &&
           step != Step::AllLeave;
}

void HostTick(coop::net::Session& s) {
    Read();
    if (g.ended) return;
    if (!g.deadline) Arm(kActMs);
    if (::GetTickCount64() > g.deadline) {
        if (g.givingUp) return End(RV::Outcome::Invalid, "a guest did not answer the abandon, after %s", Name());
        return NotMeasured(g.step == Step::Join || (g.step == Step::Solo && g.a.empty()), "no event in time (sub %d)",
                           g.sub);
    }
    if (NeedsBoth(g.step) && (!s.IsSlotConnected(1) || !s.IsSlotConnected(2)))
        return End(RV::Outcome::Invalid, "a guest left during %s", Name());
    if (!Ready()) return Waits("the guests' words");
    if (g.givingUp) {
        g.givingUp = false;
        return Next();
    }
    for (int i = 1; i <= 2; ++i)
        if (g.c[i].flags & detail::kFailed) {
            g.c[i].flags = 0;
            return NotMeasured(false, "guest %d could not do the host's word", i);
        }
    RunStep(s);
}

}  // namespace

const char* Name() { return kSteps[static_cast<size_t>(g.step)]; }
void* Me() { return coop::players::Registry::Get().Local(); }
void Arm(uint64_t boundMs) { g.deadline = ::GetTickCount64() + boundMs; }

// The rig ends a run whose drill is silent, so a wait is said again.
void Waits(const char* why) {
    if (!g_waits.For(why)) return;
    UE_LOGI("[LAPTOP-CAMERA-DRILL] at '%s', sub %d: words open %d and %d, the lane waiting %u", Name(), g.sub,
            g.c[1].pending, g.c[2].pending, LC::dev::Read().waiting);
    g_waits.Over();
}

void Unmute() {
    if (!g.muted.empty()) M::mute::Unmute(g.muted.c_str(), "");
    g.muted.clear();
}

void Next() {
    Unmute();
    detail::CancelVisit(g.visit);
    if (g.step == Step::Solo) UE_LOGI("camera drill: the host alone is done");
    g.step = static_cast<Step>(static_cast<int>(g.step) + 1);
    g.sub = 0;
    g.asked = false;
    if (g.step != Step::Count) {
        Arm(g.step == Step::Join || g.step == Step::Rejoin ? kJoinMs : kActMs);
        return;
    }
    const uint32_t unseen = g.reds.armed & ~g.reds.seen;
    if (!g.unmeasured.empty())
        End(RV::Outcome::Invalid, "not measured: %s%s%s", g.unmeasured.c_str(), unseen ? "; the reds not seen: " : "",
            g.reds.List(unseen).c_str());
    else if (unseen)
        End(RV::Outcome::Invalid, "the red '%s' was not seen", g.reds.List(unseen).c_str());
    else
        End(RV::Outcome::Pass, "every step passed");
}

void NotMeasured(bool last, const char* fmt, ...) {
    if (g.ended) return;
    char text[320] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    UE_LOGW("[LAPTOP-CAMERA-DRILL] %s, not measured: %s", Name(), text);
    g.unmeasured += (g.unmeasured.empty() ? "" : ", ") + std::string(Name());
    if (last) {
        End(RV::Outcome::Invalid, "not measured: %s; the last: %s", g.unmeasured.c_str(), text);
        return;
    }
    Unmute();
    detail::CancelVisit(g.visit);
    g_waits.Over();
    for (int i = 1; i <= 2; ++i) {
        if (!g.c[i].redsIn || !g_session->IsSlotConnected(i)) continue;
        g.c[i].giving = true;
        g.c[i].pending = 1;
        detail::SayTo(*g_session, i, Word::Abandon, 0);
    }
    g.givingUp = true;
    Arm(kActMs);
}

bool Judge(uint32_t explains, bool ok, const char* fmt, ...) {
    if (g.ended) return false;
    char text[320] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    switch (g.reds.Check(Name(), explains, ok, text)) {
    case coop::dev::DrillReds::Result::Fail:
        End(RV::Outcome::Fail, "%s: %s", Name(), text);
        return false;
    case coop::dev::DrillReds::Result::AllSeen:
        End(RV::Outcome::Fail, "every red was seen (%s); the last, %s: %s", g.reds.List(g.reds.armed).c_str(), Name(),
            text);
        return false;
    default:
        return true;
    }
}

void Send(int slot, Word word, uint32_t value) {
    ++g.c[slot].pending;
    g.c[slot].flags = 0;
    g_waits.Over();
    Arm(word == Word::Enter ? kWalkMs : kActMs);
    detail::SayTo(*g_session, slot, word, value);
}

void SendBoth(Word word, uint32_t value) {
    Send(1, word, value);
    Send(2, word, value);
}

void Go(int sub, uint64_t boundMs) {
    g.sub = sub;
    g.asked = false;
    Arm(boundMs);
}

bool ReadAll() {
    if (g.asked) return true;
    if (LC::dev::Read().waiting) {
        Waits("the host's lane to have nothing under way");
        return false;
    }
    detail::LogCameras("the host, a read");
    g.light = detail::LightDigest();
    g.aim = detail::AimDigest();
    g.name = detail::NameDigest();
    g.asked = true;
    SendBoth(Word::Read, static_cast<uint32_t>(detail::Indexed().size()));
    return false;
}

}  // namespace host

bool IsEnabled() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::laptop_camera_drill);
    return s;
}

void Tick(coop::net::Session* session) {
    namespace DM = coop::dev::drill_marker;
    using host::g;
    if (!IsEnabled() || !session || !session->running()) return;
    host::g_session = session;
    if (session->role() != coop::net::Role::Host) {
        if (!session->connected()) return;
        if (!g.clientStarted) {
            g.clientStarted = true;
            DM::Enable();
            detail::GuestReset(DM::Count(DM::Tag::kCamera));
        }
        detail::GuestTick(*session);
        return;
    }
    if (g.ended) return;
    if (!coop::host_world_settle::Settled()) return host::Waits("the host's world to settle");
    if (!host::Me() || !ue_wrap::security_camera::EnsureResolved())
        return host::Waits("the host's body and the camera class");
    if (!g.started) {
        g.started = true;
        DM::Enable();
        g.read = DM::Count(DM::Tag::kCamera);
    }
    host::HostTick(*session);
}

void OnDisconnect() {
    if (!IsEnabled()) return;
    // A host whose last guest left keeps its session and its run: the last step judges what it has then.
    auto* const s = host::g_session;
    if (s && s->running() && s->role() == coop::net::Role::Host) return;
    detail::GuestReset(0);
    host::Unmute();
    host::g = host::Run{};
    host::g_session = nullptr;
}

}  // namespace coop::dev::laptop_camera_drill
