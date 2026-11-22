// ui/voice_panel_players.h -- the voice panel's right-hand pane: every other player's voice volume. A VIEW only: it reads and writes the
// per-player volume through voice_chat's one getter and setter (SlotVolume, SetSlotVolume), never a store of its own, so the scoreboard's
// popup and any later view stay in step. Render thread only, inside the voice panel's window.

#pragma once

namespace coop::voice_chat { struct UiSnapshot; }

namespace ui::voice_panel_players {

// The pane: a heading with its (?), a name filter, and a scrolling list of one row per other connected player (the name, the voice-state
// icon, "Mute for me" and a 0..2 volume slider). The list is clipped to the rows on screen, so a crowded server costs the same as an
// empty one.
void Draw(const coop::voice_chat::UiSnapshot& voice);

}  // namespace ui::voice_panel_players
