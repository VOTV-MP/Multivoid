// ue_wrap/engine/game_mix_tap.h -- what the game plays, taken from the engine's own mix: a listener on the audio device's master
// submix copies every buffer, taken down to two channels, into a ring. Nothing outside the game is heard: no capture device and
// no loopback is opened.
//
// The listener calls are engine code that reflection does not show, so they are found in the image and proven at first use
// (sdk_profile.h kSigSubmixListenerBody), and the device is found in the engine object by the table that holds the two. A step
// that does not hold leaves no tap and says so in one log line.
//
// The engine calls the listener on its audio render thread, under its own lock: that call copies and returns. It can still come
// after the listener was taken off, since the engine carries both calls out later on its audio thread; neither the ring nor
// the listener is ever freed, so there is nothing for a late call to miss.

#pragma once

#include <atomic>
#include <cstdint>

namespace ue_wrap::game_mix_tap {

inline constexpr int kRate = 48000;

// The mix, two channels. Positions only grow; the frame of a position is at position modulo kFrames. One writer at a time.
struct Ring {
    static constexpr uint64_t kFrames = 48000;  // one second
    float frame[kFrames][2] = {};
    std::atomic<uint64_t> written{0};

    // Appends `frames` frames of `channels` interleaved samples (2 to 8, in the engine's channel order), taken down to two: the
    // front pair, a centre added to both and a surround to its own side at -3 dB, the low-frequency channel left out. 3 and 7
    // channels give the front pair alone. A sample that is no finite number counts as 0; one over 1.0 is kept, up to 8, where
    // it is held.
    void Write(const float* interleaved, int frames, int channels);
};

// Game thread. Puts the listener on the game's mix and counts one holder. False when there is no tap: the listener calls were
// not proven (for the whole process, see CodeRefused), or the audio device was not found now (asked again at the next call).
bool Acquire();

// Game thread. Gives one holder back; with none left the listener is taken off.
void Release();

// The ring the listener fills. It stands still while nothing holds the tap. Any thread.
const Ring& Mix();

// Game thread. True once the listener calls were looked for and did not hold: this version of the game gives no tap.
bool CodeRefused();

// Game thread. Says once that the game mixes at a rate other than kRate, or in fewer than 2 or more than 8 channels, when the
// listener saw that; nothing is copied then.
void LogUnusable();

// [dev] Game thread. From now to the end of the process the listener zeroes the engine's buffer after copying it, whatever
// its rate and channels: the mix is read and nothing reaches the speakers.
void DrillBlankOutput();

}  // namespace ue_wrap::game_mix_tap
