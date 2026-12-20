// ui/nameplate_heart.h -- the heart the health number wears in the stats row of a nameplate.
//
// The game has no heart picture that takes a tint (its only one is a shaded chat emoji), so this one is ours: a 12x12 white mask on
// the same grid as the HUD's hunger and stamina icons, kept as rows of text in nameplate_heart.cpp. The texture is made from those
// rows once, when a plate that needs it is first built, and tinted by the plate with the health colour. No file, no game asset.

#pragma once

namespace ui::nameplate_heart {

// The heart's texture, made at the first call and held; null when it could not be made (said once, then every call answers null:
// the health item has no heart and shows its bare number). Game thread, never per frame.
void* Texture();

}  // namespace ui::nameplate_heart
