// ui/voice_icons.h -- the three pictures of a voice: a green microphone (talking or whispering), an amber walkie-talkie
// (on the radio) and a microphone struck through in red (muted, voice off, no microphone). The nameplates and the voice
// lines draw them.
//
// They are ours, 16x16 cells with a black edge, kept as rows of text in voice_icons.cpp: the game has no microphone or walkie-talkie
// picture. No file, no game asset. The colours are in the pixels, so a surface draws them untinted (white).

#pragma once

namespace ui::voice_icons {

enum class Icon : int { Talking, Radio, Muted, Count };

// The picture of `icon`, made at its first call and held; null when it could not be made (said once a picture, not tried again:
// that icon stays blank). Game thread; the first call encodes and imports, so a surface asks for it when it is built.
void* Texture(Icon icon);

}  // namespace ui::voice_icons
