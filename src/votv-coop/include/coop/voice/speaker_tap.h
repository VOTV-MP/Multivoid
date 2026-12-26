// coop/voice/speaker_tap.h -- listens to what an output device is given to play (WASAPI loopback; Proton gives the sink's monitor), the
// game and every other program with it, and hands it to the echo canceller. Nothing of it is kept or sent.
//
// Start and Stop run on the game thread, before the microphone opens and before the canceller stops; the device's callback feeds
// EchoCanceller::Reference.

#pragma once

#include <string>

namespace coop::voice {

class EchoCanceller;

class SpeakerTap {
public:
    ~SpeakerTap() { Stop(); }

    // `device`: an output device's name substring, "" for the system's default, which it follows when the player changes it. False when
    // the system gives no such recording.
    bool Start(const std::string& device, EchoCanceller& to);
    void Stop();

private:
    void* device_ = nullptr;   // ma_device*
    void* context_ = nullptr;  // ma_context*
};

}  // namespace coop::voice
