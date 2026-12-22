// ue_wrap/chat/emoji_brush.h -- the game's own brush of each built-in emoji, by shortcode.
//
// The game's emoji table carries an FSlateBrush per row, which is how the game draws its emoji in UMG: a UImage given that
// brush draws the emoji, with no atlas and no render pass (emoji_sheet is the other reader of the same table, for the
// overlay's atlas). Engine-wrapper layer (principle 7): no coop, network or UI state. GAME THREAD only.

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ue_wrap::chat_emoji {

// Idle: the table is not loaded yet (a world that is not up, or a load waiting out its retry). Ready: every shortcode
// answers. Off: three loads failed; no emoji this run, and a shortcode in a line stays text.
enum class BrushState : uint8_t { Idle, Ready, Off };

// Takes the next step toward the table (loads it, pins it, and indexes its rows by lower-cased shortcode) and says where it
// stands. Cheap once Ready or Off.
BrushState BrushTable();

// The brush of the emoji `shortcode` names (any case), the address of the FSlateBrush inside the pinned table's row, valid
// while the process lives. Null when the table is not Ready or has no such row.
const void* BrushFor(std::string_view shortcode);

// Every shortcode of the table, as the table writes it and in its order. Empty until Ready.
const std::vector<std::string>& Names();

// The shortcodes that begin with `prefix`, then those that hold it elsewhere (any case), each part in the table's order.
std::vector<std::string> Suggest(std::string_view prefix);

// Increments when the table becomes Ready, for a cache of anything built from a line's shortcodes.
uint32_t BrushRevision();

}  // namespace ue_wrap::chat_emoji
