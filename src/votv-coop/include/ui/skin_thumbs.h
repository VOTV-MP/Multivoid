// ui/skin_thumbs.h -- the pictures of each skin, baked once from the skin itself and kept.
//
// A picture is a portrait of the preview mannequin (coop/player/skin_preview) wearing the skin and looking straight out of
// it, its head (128x128) or its whole figure (320x400), shot by ue_wrap/engine/scene_capture (ShootPortrait) and stored as
// a PNG in <mod data>/skin_thumbs/. The file's name carries the framing, its bake's version and the stamp of every pak
// under LogicMods and its folders (skins::PakStamp), so a changed pak, or a bake that changed, finds no file and is baked
// again; a skin's earlier files of that framing are deleted when it is. Presentation only: no gameplay or wire state. Game
// thread only.
//
// The bake takes the mannequin, which stands in a gameplay world and in the main menu, and costs a fraction of a frame a skin, one skin a
// tick, and only while the caller says a surface that shows pictures is on screen (Tick's `shown`). A world change gives up
// the picture in progress and every texture held (the world-change listener of world_identity), and it is taken again from
// the queue.

#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace ui::skin_thumbs {

enum class State : unsigned char {
    Unknown,   // never requested
    Queued,    // no picture yet
    Baking,    // the mannequin is putting the skin on, or the picture is about to be shot
    Ready,     // the picture's file exists
    Failed,    // the skin could not be put on the mannequin, or the picture could not be made; not asked again this run
};

// What of the body a picture holds. Each skin has one of each, asked for, baked and kept apart.
enum class Framing : unsigned char { Head, Figure };

// Adds each name whose picture file of that framing is missing or stale to the bake queue; one already known keeps its
// state while its file name is the same. Names are the catalog's skins (a name that is not a valid skin name is skipped).
void Request(const std::vector<std::string>& names, Framing framing);

// One step of the bake: at most one picture shot per call. `shown` is whether a surface that shows pictures is on screen;
// false pauses the bake.
void Tick(bool shown);

// The surface that shows pictures went off screen: a shot timed across the frames it needs is timed again when the surface returns.
// Called on that edge, not every frame (Tick(false) is called every frame of a world with no surface).
void Hidden();

// The skin's picture as a UTexture2D built from its file, once per file and kept (rooted against the collector), or null while
// the skin has none. Game thread.
void* TextureFor(const std::string& name, Framing framing);

State StateOf(const std::string& name, Framing framing);

// Whether the skin's picture made this run was taken with the head turned to it; true for one an earlier run left.
bool LooksOut(const std::string& name, Framing framing);

// How many requested pictures are Queued or Baking.
size_t Pending();

// Why a Failed picture is not there, in words (a literal; empty for any other state, or one never requested).
const char* WhyOf(const std::string& name, Framing framing);

// The picture file of a requested skin, or empty for one never requested.
std::wstring PathOf(const std::string& name, Framing framing);

}  // namespace ui::skin_thumbs
