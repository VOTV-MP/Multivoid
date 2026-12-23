// coop/voice/voice_keys.h -- the four voice keys (talk, whisper, radio, mute): which of their presses are the voice's. A
// press is read from the game window's messages and is taken only when no text field takes the typing at that moment; a
// taken key then reads as held until its release.

#pragma once

#include <cstdint>

namespace coop::voice_keys {

enum class Key : uint8_t { Talk, Whisper, Radio, Mute };

// The keys as Windows key codes, 0 for none. A change drops every held key. Game thread.
void SetKeys(int talk, int whisper, int radio, int mute);

// What a taken press of the mute key does; it runs on the game thread. Set once, by coop/voice/voice_chat.
void SetMuteToggle(void (*toggle)());

// Every message of the game window, before anything takes one; this takes none. The window procedure's thread: no
// reflected call is made here, and a press is judged by a task posted to the game thread.
void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam);

// `k`'s press was taken and the key is still down. Any thread.
bool Held(Key k);

// [dev] A drill posts its keys, and a posted key is never physically down. Any thread.
void SetDrillKeys(bool on);

// [dev] How many of `k`'s presses were taken and how many refused. Any thread.
struct Seen {
    uint32_t taken = 0, refused = 0;
};
Seen SeenOf(Key k);

}  // namespace coop::voice_keys
