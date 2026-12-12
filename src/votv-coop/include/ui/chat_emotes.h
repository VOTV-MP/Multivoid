// ui/chat_emotes.h -- the game's built-in emoji as one overlay texture, and the lookups and drawing for it.
//
// The emoji are read out of the game at run time by ue_wrap/chat/emoji_sheet and uploaded here as one
// BGRA atlas through ui/overlay_backend: nothing of the game's art is bundled, and a game without the
// sheet has no emoji. Every call is render-thread only unless it says otherwise.

#pragma once

#include "coop/comms/chat_rich.h"
#include "imgui.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ui::chat_emotes {

struct DrawFrame {
    void*  texHandle = nullptr;
    ImVec2 uv0{0.f, 0.f};
    ImVec2 uv1{1.f, 1.f};
};

// One run of a wrapped row: text in one style, or one emote. The widths are measured when the row is
// built, so drawing never asks the font for a size.
struct RichPiece {
    bool isEmote = false;
    bool isNick  = false;
    bool shake   = false;
    bool rainbow = false;
    coop::chat_rich::EmoteEffect emoteEffect = coop::chat_rich::EmoteEffect::None;
    std::string text;
    float widthPx = 0.f;            // the text's advance, or the emote's advance, at the wrap px
    std::vector<float> glyphWidth;  // per UTF-8 character, for an animated piece only
};

// The pieces between two wrap points.
struct RichRow {
    float widthPx = 0.f;
    std::vector<RichPiece> pieces;
};

// A line carries inline emoji and the [shake] and [rainbow] effects (coop/comms/chat_rich). The effects
// draw a character at a time, five draws each, so a frame animates at most this many characters on each
// surface that draws a rich row, and draws the rest of an animated run still. Each surface has its own
// budget, so the frame's cost is bounded by their sum and one surface never stills another's effects.
inline constexpr unsigned kAnimGlyphBudget = 96;

// The surfaces that draw rich rows: the chat feed, and the overhead bubbles of every peer together.
enum class Surface : uint8_t { ChatLog, Bubbles };

// One surface's account for one frame: characters animated so far, and whether a run was drawn still
// because the budget was spent. `unlimited` is the dev row chat_view_nobudget: no animation budget.
struct AnimBudget {
    unsigned drawn = 0;
    bool capped = false;
    bool unlimited = false;
};

// The surface's account for the current frame, zeroed when a new ImGui frame has begun. Render thread only.
AnimBudget& FrameAnimBudget(Surface surface);

// Loading: the atlas is not up yet (extracting, uploading, or waiting out a retry). Ready: every lookup
// below answers. Off: the extraction or the upload failed on every bounded attempt and is not tried again
// this run; no emoji, and a shortcode in a line stays text.
enum class LoadStatus : uint8_t { Loading, Ready, Off };

// Take the next step toward the atlas: ask for the extraction, then upload it. Called every frame by the
// surfaces that draw emoji; a no-op once the atlas is Ready or Off.
void EnsureLoaded();

// Any thread.
LoadStatus Status();

// Increments whenever the set of available emotes changes, for wrap-memo and suggestion invalidation. Any thread.
uint32_t Revision();

// Textures uploaded so far: 1 once the atlas is up, never more. Any thread.
unsigned UploadCount();

bool HasEmote(std::string_view name);

// The emote's texture and cell. False for a name the atlas does not have.
bool ResolveFrame(std::string_view name, DrawFrame& out);

// Every emote name, in the picker's category order. Empty until the atlas is Ready.
const std::vector<std::string>& Names();

// Names matching `prefix`: prefix matches first, then substring matches.
std::vector<std::string> Suggest(std::string_view prefix);

// Draw an emote centered at `center` with base square side `sizePx`.
void Draw(ImDrawList* dl,
          const DrawFrame& frame,
          ImVec2 center,
          float sizePx,
          float alpha,
          coop::chat_rich::EmoteEffect effect,
          double timeSec);

// Wrap a UTF-8 line into at most `maxRows` rows (`outRows` is cleared first): the parsed segments flow
// left to right, an emote taking `emoteAdvancePx` and text breaking at the font's word-wrap positions.
// `nickBegin`/`nickLen` mark the speaker's nick span, which must already fit the line. `plainText` reads
// the whole line as one run of plain text: no tags, no emotes (the dev red chat_bubble_rich_off).
void WrapRichText(std::string_view line,
                  size_t nickBegin,
                  size_t nickLen,
                  ImFont* font,
                  float px,
                  float wrapW,
                  float emoteAdvancePx,
                  int maxRows,
                  std::vector<RichRow>& outRows,
                  bool plainText = false);

// Draw one wrapped row with its top-left at `pos`. `scaleMul` scales text, emotes and advances uniformly
// without re-wrapping (distance and pop-in scaling on an overhead bubble). Animated characters take their
// share of `budget`; `animCharIdx` carries the effect phase across the rows of one block.
void DrawRichRow(ImDrawList* dl,
                 const RichRow& row,
                 ImFont* font,
                 float px,
                 float rowH,
                 float emoteSizePx,
                 float emoteAdvancePx,
                 ImVec2 pos,
                 ImU32 bodyCol,
                 ImU32 nickCol,
                 ImU32 outlineCol,
                 float outlinePx,
                 float alpha,
                 double timeSec,
                 float shakeAmpPx,
                 AnimBudget& budget,
                 int& animCharIdx,
                 float scaleMul = 1.f);

}  // namespace ui::chat_emotes
