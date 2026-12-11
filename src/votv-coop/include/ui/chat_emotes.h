// ui/chat_emotes.h -- render-thread atlas & custom GIF/PNG emote cache for chat.

#pragma once

#include "coop/comms/chat_rich.h"
#include "imgui.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ui::chat_emotes {

struct EmoteInfo {
    std::string name;
    bool        animated = false;
    bool        isCustom = false;
};

struct DrawFrame {
    void*  texHandle = nullptr;
    ImVec2 uv0{0.f, 0.f};
    ImVec2 uv1{1.f, 1.f};
};

// Ensure VotV's built-in emoji atlas and any custom GIF/PNG files under Mods/Multivoid/emotes/
// are loaded into GPU textures. Render thread only.
void EnsureLoaded();

// Increments whenever the set of available emotes changes (for wrap-memo invalidation).
uint32_t Revision();

bool HasEmote(std::string_view name);

// Resolve an emote's current frame (stepping animated GIF spritesheets by `timeSec`).
bool ResolveFrame(std::string_view name, double timeSec, DrawFrame& out);

// List all loaded emotes (built-ins first, then custom GIFs/PNGs).
std::vector<EmoteInfo> All();

// Suggest emotes matching `prefix` (prefix matches first, then substring matches).
std::vector<EmoteInfo> Suggest(std::string_view prefix);

// Draw an emote centered at `center` with base square side `sizePx`.
void Draw(ImDrawList* dl,
          const DrawFrame& frame,
          ImVec2 center,
          float sizePx,
          float alpha,
          coop::chat_rich::EmoteEffect effect,
          double timeSec);

}  // namespace ui::chat_emotes
