// ui/nameplate_bubble.h -- the overhead chat bubble of a remote player, as the first child of that player's native nameplate,
// over the plate's body.
//
// The line is a peer's last chat message. Its rows are ui/chat_line's (words, the game's emoji, the [shake] and [rainbow]
// characters), here centred, at most 240 Slate units wide (times the size pref) and at most five, in a VerticalBox that
// grows upward from the plate's bottom-centre pivot. Rebuilt only when the line, the emote table or the dev red changes.
// Per tick it writes the pop-in and fade (scale, drop, opacity of the whole bubble) when they move, and ui/chat_line runs
// the effects of the animated pieces from one budget shared by every bubble. The plate's own opacity (distance, occlusion)
// rides down to the bubble through UMG. The plate is placed by its body alone; where the bubble must move to stay on the screen
// is the plate's (ui/nameplate_widget, HoldBubble), and it rides the same translation as the drop.
// GAME THREAD only.

#pragma once

#include "coop/player/nameplate.h"
#include "ue_wrap/core/types.h"
#include "ui/chat_line.h"

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

namespace ui::nameplate_bubble {

// What the bubble of one plate holds. A plate owns one, and drops it with itself.
struct State {
    void* holder = nullptr;                 // the plate's first child; collapsed while there is no bubble
    void* tree = nullptr;                   // the plate's widget tree, the outer of every piece
    float pref = 1.f;                       // the size pref the pieces are sized at
    std::string line;                       // the message the rows were built from
    uint32_t emoteRev = 0;                  // the emote table state that build saw
    bool plain = false;                     // built as plain text (the dev red)
    bool built = false;                     // a build was tried for this key (a refused one is not retried until it moves)
    ui::chat_line::Built content;           // what that build made
    bool layoutDirty = false;               // the bubble was rebuilt or shown or hidden: its size moved; the plate clears it
    bool appeared = false;                  // a line came up, a new one or the same shown again; the plate clears it
    ue_wrap::FVector2D hold{};              // the translation that keeps it on the screen, in the plate's units
    uint8_t vis = 0xFF;                     // the holder's visibility last written; 0xFF = none yet
    float scale = -1.f, dropPx = 1e9f, opacity = -1.f;   // the pop-in, drop and fade last written
};

// The holder, added as the first child of the plate's vertical box `plateBox` (built in `tree`), with the gap below it. Called
// while the plate is built, before it is on the viewport. False when a part does not build or attach.
bool Attach(State& s, void* tree, void* plateBox, float pref);

// Brings the bubble to the plate's snapshot: builds when the line changed, writes what moved, hides it without a line.
void Update(State& s, const coop::nameplate::Plate& pl);

// Whether the bubble is drawn.
bool Shown(const State& s);

// The gap between the bubble and the body under it, in the plate's units.
float Gap(const State& s);

// Moves the painted bubble `offset` (the plate's units) from where the plate's layout stands it, beside its pop-in drop; written
// only when it changed. A hidden bubble takes none, and is hidden with none.
void Hold(State& s, const ue_wrap::FVector2D& offset);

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
