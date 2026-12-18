// ui/chat_view.h -- the chat surface: the passive feed AND the T-activated history reveal
// (render thread, ImGui). hud.cpp keeps the stateless passive overlays (the bubble over a
// nameplate, object and bone ESP, the voice badge).
//
// TWO THINGS ARE DRAWN FROM ONE STORE. While chat is closed this is the feed it always was: up
// to six live lines fading on their TTL. Pressing T ramps in the RETAINED tier as well -- the
// lobby's history -- and every row goes opaque for as long as the surface is up. The ramp lives
// HERE, on the render side, and the store's published alpha stays the pure TTL curve: folding
// the reveal into the published value would make a retained row's alpha jump 0 -> 1, which is
// precisely the "can't happen" condition the store's resurrection probe watches for.
//
// New messages ALWAYS arrive and move the view while you read. The one exception is a reader who
// has deliberately paged back with PgUp/PgDn; that pins the view until they page forward past
// the newest line, or close chat.

#pragma once

namespace ui::chat_view {

// Draw the feed / reveal. Call from the per-frame ImGui pass, inside the frame
// (it reads ImGui key state) and before the interactive surfaces so they layer on
// top. No-ops when there is nothing to show.
void Draw();

// What the animation budget has done: the most characters any one frame animated since the peak was last
// reset (above chat_emotes::kAnimGlyphBudget only under the dev row chat_view_nobudget) and the frames since the process
// began that spent the whole budget with an animated run still to draw. Any thread.
struct AnimStats {
    unsigned peakGlyphs;
    unsigned cappedFrames;
};
AnimStats ReadAnimStats();

// Zero the peak, so a drill judges the frames of its own run and not an earlier session's. Any thread.
void ResetAnimPeak();

}  // namespace ui::chat_view
