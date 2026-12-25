// ui/chat_line.h -- one chat line as rows of the game's own widgets, built the same way for everything that shows a line.
//
// coop/comms/chat_rich parses the line into text runs and emotes; the rows are a TextBlock per word, an Image per emote with
// the game's own brush (ue_wrap/chat/emoji_brush), and a TextBlock per character in a [shake] or [rainbow] run (96 a line;
// the rest of a run is plain words). The pieces are measured by the engine (ForceLayoutPrepass) and grouped greedily into
// rows of at most `wrapPx` Slate units. A user builds into a holder of its own and keeps the Built for the effects.
// GAME THREAD only.

#pragma once

#include "ue_wrap/core/types.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace ui::chat_line {

// One piece whose look changes every tick: a character under [shake] or [rainbow], or an emote with an effect.
struct AnimPiece {
    enum class Kind : uint8_t { Char, EmoteShake, EmotePulse, EmoteSpin };
    void*    widget = nullptr;
    Kind     kind = Kind::Char;
    bool     shake = false;     // a Char: moves
    bool     rainbow = false;   // a Char: takes the running hue
    int      index = 0;         // the effect phase: the character's place among the animated ones, an emote's among the emotes
    uint32_t colour = 0;        // a Char under rainbow: the 8-bit RGB last written, so a colour is written only when it moves
};

// How the rows look. The pieces are outlined in black.
struct Style {
    int      px = 14;                  // the text size
    float    wrapPx = 240.f;           // a row's most Slate units
    unsigned maxRows = 5;              // the rows past this are not made
    uint8_t  rowAlign = 2;             // a row's horizontal alignment (ui::native_screen's kLeft or kCenter)
    ue_wrap::FLinearColor body;        // every run but the nick's
    ue_wrap::FLinearColor nick;        // the run inside the line's nick span
    ue_wrap::FLinearColor tag;         // the channel's name before the line
};

// Why a build refused; the user that builds says it in its own log.
enum class Fault : uint8_t {
    None,
    Stage,    // the box the pieces are measured in did not build
    Piece,    // a piece did not build or measure
    Attach,   // the rows did not attach to the holder
};

// What one build made.
struct Built {
    std::vector<AnimPiece> anims;
    unsigned rows = 0, emotes = 0, effectEmotes = 0, animatedRuns = 0;
    unsigned animChars = 0;            // the Char pieces among `anims`: what one effect step costs of the budget
    float    emotePx = 0.f;            // an emote's square in this line
    int64_t  effectStep = -1;          // the 30 Hz step the effects were last written in; a rebuild keeps it
    Fault    fault = Fault::None;
};

// The most characters one effect step animates over the lines of one budget.
inline constexpr unsigned kStepBudget = 96;

// One effect step's account of animated characters. Each user owns one: its lines share it, at most kStepBudget a step.
// Counted are the characters under [shake] and [rainbow]; an emote's effect is written without being counted. Lines are
// served in the order the user runs them, and one the step has no room for waits: the chat runs its newest first, so
// older animated rows wait while newer ones spend the step's budget.
struct Budget {
    int64_t  step = -1;                // the step `used` counts
    unsigned used = 0;
    unsigned peak = 0;                 // the most characters one step animated
};

// The rows of `line` built into `holder` in place of what it held, `tree` the outer of every piece. `tag`, when not empty,
// stands first on the first row as "[tag] " in plain words. `nickBegin` and `nickLen` are the nick's byte span in `line`,
// 0 and 0 for none; `plain` builds the line as one plain run, with no tags, emotes or nick.
// A failed build leaves the holder with no rows, says false and names the step in `out.fault`. True with no rows: the line
// holds nothing to show.
bool Build(void* tree, void* holder, std::string_view tag, std::string_view line, size_t nickBegin, size_t nickLen,
           const Style& style, bool plain, Built& out);

// The effects of the animated pieces, from the one clock, once a 30 Hz step: only these are written, and a colour only when
// its 8-bit value moved. `px` is the line's base size, which the shake's travel follows. A line the step's budget does not
// reach keeps its last look until the next step.
void RunEffects(Built& built, float px, Budget& budget);

}  // namespace ui::chat_line
