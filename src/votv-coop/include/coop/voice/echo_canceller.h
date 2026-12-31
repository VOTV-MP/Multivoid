// coop/voice/echo_canceller.h -- takes out of the microphone what the player's own speakers put into it: the other players' voices and
// the game. It reads the game's own mix (ue_wrap/engine/game_mix_tap), learns the way from each of its two channels through the room to
// the microphone, and subtracts what must have come that way.
//   - The way is a partitioned filter in the frequency domain, 200 ms long, adapted as a Kalman filter: each part keeps how unsure it
//     is, so it learns fast when it knows nothing and hardly moves while the player speaks.
//   - How far behind the speakers the microphone is (a few ms by wire, over 200 by Bluetooth) is found by itself, up to half a second.
//   - What the filter leaves is taken down per band, by how much of the band the echo explains. With no echo (headphones) nothing is
//     explained and the voice passes as it came.
// Until the mix first moves a frame passes as it came; from then on it adds 30 ms of delay. The room's noise is not its work:
// coop/voice/noise_suppressor follows it.
//
// The mix is written by the engine's render thread into the tap's ring; Process runs on the microphone's thread and only reads it. Start
// and Stop run with the capture device closed. No allocation outside Start, no engine access.

#pragma once

#include "ue_wrap/engine/game_mix_tap.h"

#include <atomic>
#include <cstdint>
#include <memory>

namespace coop::voice {

class EchoCanceller {
public:
    static constexpr int kSamples = 960;  // one 20 ms capture frame at 48 kHz

    EchoCanceller();
    ~EchoCanceller();

    // `reference` is what the speakers are given, two channels at 48 kHz; it stays the caller's and must outlive Stop. What it
    // already holds is not read.
    void Start(const ue_wrap::game_mix_tap::Ring& reference);
    void Stop();
    bool Running() const { return state_ != nullptr; }

    // One frame of kSamples, in place.
    void Process(int16_t* samples);

    // How far the echo is behind the speakers' signal in ms, -1 while none was found. Any thread.
    int DelayMs() const { return delayMs_.load(std::memory_order_relaxed); }

private:
    struct State;
    std::unique_ptr<State> state_;
    std::atomic<int> delayMs_{-1};
};

// Where the filter reads the reference ring next, both positions in frames since the ring began: `read`, or just behind the
// writer when the writer is about to pass the reading or has passed it.
uint64_t NextRead(uint64_t written, uint64_t read);

// The boot's check of NextRead. False, with a line for each, when a row does not hold.
bool RunNextReadSelftest();

}  // namespace coop::voice
