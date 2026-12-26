// coop/voice/echo_canceller.h -- takes out of the microphone what the player's own speakers put into it: the other players' voices and
// the game. It hears the speakers' signal (coop/voice/speaker_tap), learns the way from each of two channels through the room to the
// microphone, and subtracts what must have come that way.
//   - The way is a partitioned filter in the frequency domain, 200 ms long, adapted as a Kalman filter: each part keeps how unsure it
//     is, so it learns fast when it knows nothing and hardly moves while the player speaks.
//   - How far behind the speakers the microphone is (a few ms by wire, over 200 by Bluetooth) is found by itself, up to half a second.
//   - What the filter leaves is taken down per band, by how much of the band the echo explains. With no echo (headphones) nothing is
//     explained and the voice passes as it came.
// It adds 30 ms of delay. The room's noise is not its work: coop/voice/noise_suppressor follows it.
//
// Reference runs on the speaker tap's callback, Process on the microphone's; between them is one ring. Start and Stop run with neither
// device open. No allocation outside Start, no engine access.

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

namespace coop::voice {

class EchoCanceller {
public:
    static constexpr int kSamples = 960;  // one 20 ms capture frame at 48 kHz

    EchoCanceller();
    ~EchoCanceller();

    void Start();
    void Stop();
    bool Running() const { return state_ != nullptr; }

    // What the speakers are given: interleaved stereo at 48 kHz.
    void Reference(const float* stereo, int frames);
    // One frame of kSamples, in place.
    void Process(int16_t* samples);

    // How far the echo is behind the speakers' signal in ms, -1 while none was found. Any thread.
    int DelayMs() const { return delayMs_.load(std::memory_order_relaxed); }

private:
    struct State;
    std::unique_ptr<State> state_;
    std::atomic<int> delayMs_{-1};
};

}  // namespace coop::voice
