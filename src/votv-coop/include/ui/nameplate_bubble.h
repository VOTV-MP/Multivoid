// ui/nameplate_bubble.h -- the overhead chat bubble of a remote player, as the first child of that player's native nameplate.
//
// The line is a peer's last chat message (coop/comms/chat_rich parses it into text runs and emotes). The bubble is built once
// per message from UMG pieces: a TextBlock per word, an Image per emote carrying the game's own brush (ue_wrap/chat/
// emoji_brush), a TextBlock per character in a [shake] or [rainbow] run (96 a message; the rest of a run is plain words).
// The pieces are measured by the engine (ForceLayoutPrepass), grouped greedily into centred rows of at most 240 Slate
// units (times the size pref) and at most five rows, and the rows stand in a VerticalBox that grows upward from the
// plate's bottom-centre pivot. Rebuilt only when the line, the emote table or the dev red changes. Per tick it writes the
// pop-in and fade (scale, drop, opacity of the whole bubble) when they move, and the effects of the animated pieces only, at
// 30 Hz, from one budget of 96 animated characters a step shared by every bubble (a bubble the budget does not reach keeps
// its last look until the next step). The plate's own opacity (distance, occlusion) rides down to the bubble through UMG.
// GAME THREAD only.

#pragma once

#include "coop/player/nameplate.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ui::nameplate_bubble {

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

// What the bubble of one plate holds. A plate owns one, and drops it with itself.
struct State {
    void* holder = nullptr;                 // the plate's first child; collapsed while there is no bubble
    void* tree = nullptr;                   // the plate's widget tree, the outer of every piece
    float pref = 1.f;                       // the size pref the pieces are sized at
    std::string line;                       // the message the rows were built from
    uint32_t emoteRev = 0;                  // the emote table state that build saw
    bool plain = false;                     // built as plain text (the dev red)
    bool built = false;                     // a build was tried for this key (a refused one is not retried until it moves)
    std::vector<AnimPiece> anims;
    unsigned rows = 0, emotes = 0, effectEmotes = 0, animatedRuns = 0;
    unsigned animChars = 0;                 // the Char pieces among `anims`: what one effect step costs of the shared budget
    int64_t effectStep = -1;                // the 30 Hz step the effects were last written in
    bool layoutDirty = false;               // the bubble was rebuilt or shown or hidden: the plate's size moved; the plate clears it
    uint8_t vis = 0xFF;                     // the holder's visibility last written; 0xFF = none yet
    float scale = -1.f, dropPx = 1e9f, opacity = -1.f;   // the pop-in, drop and fade last written
};

// The holder, added as the first child of the plate's vertical box `plateBox` (built in `tree`), with the gap below it. Called
// while the plate is built, before it is on the viewport. False when a part does not build or attach.
bool Attach(State& s, void* tree, void* plateBox, float pref);

// Brings the bubble to the plate's snapshot: builds when the line changed, writes what moved, hides it without a line.
void Update(State& s, const coop::nameplate::Plate& pl);

// [dev] What the bubble of one peer slot holds, read from the pieces the build made, published on the first tick that shows the
// armed line past its pop-in with the emote table settled (Ready or Off), or at once when the build failed (`failed`, with
// `seen`). A drill arms the probe for the exact line it will have said (ArmProbe); only that line's bubble publishes, and
// unarmed the update stores nothing. `emotes` counts the emote pieces, `effectEmotes` those with a spin, shake or pulse,
// `animatedRuns` the animated text runs. Reads: any thread.
struct Probe {
    bool     seen = false;
    bool     failed = false;
    unsigned rows = 0;
    unsigned emotes = 0;
    unsigned effectEmotes = 0;
    unsigned animatedRuns = 0;
};
Probe ReadProbe(int slot);

// Arm `slot`'s probe for `line` (a bubble's message text) and clear what it held; any thread. A drill arms it before the line is
// said, and DisarmProbes (every slot) when its session ends.
void ArmProbe(int slot, std::string_view line);
void DisarmProbes();

}  // namespace ui::nameplate_bubble
