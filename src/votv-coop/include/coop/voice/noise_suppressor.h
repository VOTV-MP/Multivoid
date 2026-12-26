// coop/voice/noise_suppressor.h -- takes the room out of the microphone: fans, keys, hum and hiss, leaving the voice. RNNoise 0.2 (a
// small recurrent network, third_party/rnnoise) over 10 ms frames, then a gate on the network's own voice probability, which takes
// down what is left of a click between words. It adds 20 ms of delay. The weights are embedded in the DLL.
//
// Start and Stop run where the capture device is opened and closed, Process on the device's callback alone, with no allocation.

#pragma once

#include <cstddef>
#include <cstdint>

struct DenoiseState;
struct RNNModel;

namespace coop::voice {

class NoiseSuppressor {
public:
    static constexpr int kSamples = 960;  // one 20 ms capture frame at 48 kHz

    ~NoiseSuppressor() { Stop(); }

    // `weights` stay the caller's and must outlive Stop. False when they are not the network's; Process then leaves the frame as it came.
    bool Start(const void* weights, size_t size);
    void Stop();
    bool Running() const { return state_ != nullptr; }

    // One frame of kSamples, in place. How likely it holds a voice, 0..1; 1 when not running.
    float Process(int16_t* samples);

private:
    ::DenoiseState* state_ = nullptr;
    ::RNNModel* model_ = nullptr;
    int   settleFrames_ = 0; // 10 ms frames left until the network is believed
    int   holdFrames_ = 0;   // 10 ms frames the gate stays open after the last voice
    float gate_ = 0.0f;
};

// The weights embedded in this DLL (resources/noise_model.rc). False when the resource is not there.
bool EmbeddedNoiseModel(const void*& weights, size_t& size);

}  // namespace coop::voice
