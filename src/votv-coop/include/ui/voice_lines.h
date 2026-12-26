// ui/voice_lines.h -- the voice lines: who is heard over the radio and what the player's own voice is doing, in the
// lower left corner of the game's screen, above the vitals.
//
// Each other player heard over the radio has a line, `name (radio)`, in slot order from the top. The last line is the
// player's own and stands only while it is true: talking, whispering, on the radio (or the radio key held while nobody
// hears it), muted, or a talk key held with no microphone. One of the game's icons stands before each. A UserWidget of our own on the viewport in the HUD's stat
// font, held through ui/native_surface from the first line on, its lines collapsed while nothing is said; it leaves under the
// pause menu and with nobody connected. It takes no input.

#pragma once

#include "coop/player/players_registry.h"  // kMaxPeers

namespace coop::net { class Session; }

namespace ui::voice_lines {

// Once per game-thread pump tick. `session` is null before the harness has one.
void Tick(const coop::net::Session* session);

// The mod's language changed (coop/language): the next tick writes the standing lines again.
void OnLanguageChanged();

// What the last Tick left on the screen, for a drill: whether a line is on the viewport, how many stand, and
// each standing line's text block and image, top to bottom. Game thread.
struct View {
    bool shown;
    int rows;
    void* text[coop::players::kMaxPeers];
    void* icon[coop::players::kMaxPeers];
};
View Look();

}  // namespace ui::voice_lines
