// ui/chat_emotes.h -- the game's built-in emoji as one overlay texture, and the lookups and drawing for it.
//
// The emoji are read out of the game at run time by ue_wrap/chat/emoji_sheet and uploaded here as one
// BGRA atlas through ui/overlay_backend: nothing of the game's art is bundled, and a game without the
// sheet has no emoji. Every call is render-thread only unless it says otherwise.

#pragma once

#include "coop/comms/chat_rich.h"
#include "imgui.h"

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

}  // namespace ui::chat_emotes
