// coop/dev/laptop_power_drill_client.cpp -- the client's half of coop/dev/laptop_power_drill: it does what the host's
// words ask (walk to the computer, press it, report its settled state, leave) and judges nothing but its own means.

#include "laptop_power_drill_detail.h"

#include "coop/dev/laptop_power_walk.h"
#include "coop/interactables/laptop_power_intent.h"
#include "coop/net/session.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady, FleeAfterGameTravel

#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/laptop.h"

#include <windows.h>

#include <vector>

namespace coop::dev::laptop_power_drill::detail::client {
namespace {

namespace LP = coop::laptop_power;
namespace PI = coop::laptop_power_intent;
namespace L  = ue_wrap::laptop;
namespace RF = coop::requester_feedback;
namespace RV = coop::rig_verdict;
namespace Walking = coop::dev::laptop_power_walk;

bool     g_ready = false;
bool     g_walking = false;
Walking::Walk g_walk;
uint32_t g_pressStep = 0;  // the step whose press is asked, 0 none
bool     g_asked = false;
uint32_t g_ask = 0;
bool     g_leave = false;
uint64_t g_soundsBase = 0;
std::vector<uint32_t> g_chainStarts;  // queued by the observer, sent at the tick

uint32_t Capped(uint64_t n) { return n > 15 ? 15u : static_cast<uint32_t>(n); }

// The press the host asked for, made before this computer's own chain has begun.
void PressAsAsked(coop::net::Session& s, uint32_t step) {
    const LP::View v = LP::Read();
    void* const computer = L::Instance();
    if (!computer || LP::InFlight(computer)) {
        Finish(RV::Outcome::Invalid, "step %u: the client's own chain had begun when it was to press", step);
        return;
    }
    const uint64_t sentBefore = PI::CountsNow().sent;
    g_soundsBase = RF::CountsNow().soundsMade;
    if (!detail::Press(kPowerAction)) return;
    // The press is refused and asked of the host: a chain it started here says it was not refused.
    const uint32_t armed = LP::Read().counts.armed;
    const uint64_t sent = PI::CountsNow().sent;
    if (armed != v.counts.armed) {
        Finish(RV::Outcome::Fail,
               "step %u: the client's press ran on its own computer: armed %u -> %u, requests sent %llu -> %llu", step,
               v.counts.armed, armed, static_cast<unsigned long long>(sentBefore),
               static_cast<unsigned long long>(sent));
        return;
    }
    if (sent == sentBefore) {
        Finish(RV::Outcome::Invalid, "step %u: the client's press reached neither the gate nor its computer", step);
        return;
    }
    SendWord(s, Word::Pressed, step);
}

void Report(coop::net::Session& s, const LP::View& v) {
    uint32_t arg = g_ask & 0xFF;
    if (v.power.isOpened) arg |= kReportOpened;
    if (v.session.hostKnown) arg |= kReportHostKnown;
    if (v.session.hostKnown && v.session.first.chain != 0) arg |= kReportFirstChain;
    arg |= Capped(RF::CountsNow().soundsMade - g_soundsBase) << kSoundsShift;
    arg |= Capped(v.session.presses) << kPressesShift;
    arg |= Capped(v.session.shortened) << kShortenedShift;
    UE_LOGI("pc-power-drill: client settled: isOpened=%d powered=%d, lane presses=%u shortened=%u", v.power.isOpened,
            v.power.powered, v.session.presses, v.session.shortened);
    SendWord(s, Word::Report, arg);
}

}  // namespace

void Tick(coop::net::Session& s) {
    if (!g_ready) {
        if (!coop::net_pump::HasAnnouncedWorldReady() ||
            coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle)
            return;
        const LP::View v = LP::Read();
        if (!v.computer) return;
        if (!v.watching) {
            Finish(RV::Outcome::Invalid, "the client's watch on the computer's graph is not live");
            return;
        }
        if (!v.session.hostKnown) return;  // the joiner's level arrives at its world-ready
        g_ready = true;
        g_soundsBase = RF::CountsNow().soundsMade;
        UE_LOGI("pc-power-drill: client ready (isOpened=%d powered=%d)", v.power.isOpened, v.power.powered);
        SendWord(s, Word::Ready, 0);
        return;
    }
    for (const uint32_t at : g_chainStarts) SendWord(s, Word::ChainStart, at);
    g_chainStarts.clear();
    if (g_walking) {
        const Walking::Walk::State walked = g_walk.Poll();
        if (walked == Walking::Walk::State::Working) return;
        g_walking = false;
        if (walked == Walking::Walk::State::Failed) {
            Finish(RV::Outcome::Invalid, "the client did not reach the computer: %s", g_walk.Why());
            return;
        }
        SendWord(s, Word::AtComputer, 1);
    }
    if (g_pressStep) {
        const uint32_t step = g_pressStep;
        g_pressStep = 0;
        PressAsAsked(s, step);
        return;
    }
    if (g_asked) {
        const LP::View v = LP::Read();
        // Settled, with no comparison still to run, on a computer powered as the host's.
        if (Settled(v) && !v.session.comparePending && v.power.powered == ((g_ask & kAskPowered) != 0)) {
            g_asked = false;
            Report(s, v);
        }
        return;
    }
    if (g_leave) {
        g_leave = false;
        UE_LOGI("pc-power-drill: client leaves its session");
        // The menu's own leave, posted as coop/player/run_end_travel posts it: never inside this tick.
        ue_wrap::game_thread::Post([session = &s] {
            if (session->running())
                coop::net_pump::FleeAfterGameTravel(*session, "pc power drill: the client leaves");
        });
    }
}

void OnWord(Word word, uint32_t arg) {
    switch (word) {
    case Word::Walk:
        g_walk.Reset();
        g_walking = true;
        break;
    case Word::Press: g_pressStep = arg; break;
    case Word::Ask:
        g_asked = true;
        g_ask = arg;
        break;
    case Word::Leave: g_leave = true; break;
    default: break;
    }
}

void OnFollowed(const LP::Followed& f) {
    if (f.entry == LP::kEntryPress && !f.before.anim && f.after.anim)
        g_chainStarts.push_back(static_cast<uint32_t>(::GetTickCount64() & 0xFFFFFF));
}

void Reset() {
    g_walk.Reset();
    g_ready = g_walking = g_asked = g_leave = false;
    g_pressStep = g_ask = 0;
    g_soundsBase = 0;
    g_chainStarts.clear();
}

}  // namespace coop::dev::laptop_power_drill::detail::client
