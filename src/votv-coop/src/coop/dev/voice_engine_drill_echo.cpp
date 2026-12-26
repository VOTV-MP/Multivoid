// coop/dev/voice_engine_drill_echo.cpp -- the voice engine drill's echo arm; see coop/dev/voice_engine_drill.h.
// The host stands in range and reads its master mix at the tone's frequency. A TAIL is the median reading from 80 to 250 ms after the voice
// stopped (the first reading under half its level that no other half follows), as a share of that level: the game's outdoor reverb returns a sound after 0.3 s, so in
// that window the reverb still gives the tone back. Two tails: with the game's `noreverb` effect on, which is the place's own sound, then
// with its `Mountains2`. PASS when the second is at most 2%. A first tail over 2% says INVALID: the place is too loud to judge in. Both
// effects go on under the drill's own tag, over the game's. Red, on the host: voice_reverb_on.

#include "voice_engine_drill_detail.h"

#include "coop/player/players_registry.h"

#include "ue_wrap/engine/engine_audio_stream.h"

#include <algorithm>
#include <vector>

namespace coop::dev::voice_engine_drill::detail {
namespace {

namespace E = ue_wrap::engine;

constexpr double kStoppedShare = 0.5;
constexpr double kFromMs = 80.0, kToMs = 250.0;
constexpr size_t kMinReads = 4;
constexpr double kMaxTail = 0.02;
constexpr float  kPriority = 100.f;
constexpr wchar_t kTag[] = L"mv_voice_drill";

struct State {
    bool active = false, wet = false;
    double stoppedMs = 0, dryTail = 0;
    std::vector<double> reads;
};
State g;

}  // namespace

bool EchoBegin(void* player) {
    g = State{};
    g.active = E::ActivateReverb(player, L"noreverb", kTag, kPriority);
    if (!g.active) Invalid("the game's noreverb effect did not go on");
    return g.active;
}

Echo EchoStep(void* player, bool have, double m, double ref, double nowMs) {
    if (!have) return Echo::Running;
    if (g.stoppedMs <= 0) {
        if (m < kStoppedShare * ref) g.stoppedMs = nowMs;
        return Echo::Running;
    }
    const double since = nowMs - g.stoppedMs;
    if (since < kFromMs && m >= kStoppedShare * ref) {   // one low reading in the middle of the voice: it goes on
        g.stoppedMs = 0;
        g.reads.clear();
        return Echo::Running;
    }
    if (since < kFromMs) return Echo::Running;
    if (since <= kToMs) {
        g.reads.push_back(m);
        return Echo::Running;
    }
    if (g.reads.size() < kMinReads) {
        Invalid("only %zu readings after the voice stopped", g.reads.size());
        return Echo::Done;
    }
    std::sort(g.reads.begin(), g.reads.end());
    const double tail = g.reads[g.reads.size() / 2] / ref;
    Info("%s: %.2f%% of the voice's %.3g is left after it stopped (%zu readings)", g.wet ? "Mountains2" : "noreverb", 100.0 * tail, ref,
         g.reads.size());
    g.stoppedMs = 0;
    g.reads.clear();
    if (!g.wet) {
        g.dryTail = tail;
        if (tail > kMaxTail) {
            Invalid("%.2f%% of the voice is left with no reverb on: the place is too loud", 100.0 * tail);
            return Echo::Done;
        }
        g.wet = true;
        if (E::ActivateReverb(player, L"Mountains2", kTag, kPriority)) return Echo::Again;
        Invalid("the game's Mountains2 reverb did not go on");
        return Echo::Done;
    }
    if (tail <= kMaxTail) Pass("%.2f%% of the voice is left after it stopped, %.2f%% with no reverb on", 100.0 * tail, 100.0 * g.dryTail);
    else Fail("%.2f%% of the voice comes back after it stopped, %.2f%% with no reverb on", 100.0 * tail, 100.0 * g.dryTail);
    return Echo::Done;
}

void EchoRestore() {
    if (!g.active) return;
    g.active = false;
    if (void* const player = coop::players::Registry::Get().Local()) E::DeactivateReverb(player, kTag);
}

}  // namespace coop::dev::voice_engine_drill::detail
