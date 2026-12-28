// ue_wrap/world/hexpillar.h -- standalone engine access for VOTV's basalt pillar (hexpillar_C, 0.9.0n).
//
// Its growth is one float, `a`: its tick adds to it and its `upd` draws the mesh's height and size and the box from it.
// `ticking` off ends its growth for good. Game thread.

#pragma once

namespace ue_wrap::hexpillar {

inline constexpr const wchar_t* kClass = L"hexpillar_C";

// Whether `cls` is the pillar's class, by its name.
bool IsClass(void* cls);

// The pillar's growth. False when `a` did not resolve.
bool ReadGrowth(void* pillar, float& out);

// The growth written, nothing drawn: for a pillar whose begin play has not run.
bool WriteGrowth(void* pillar, float a);

// The game's own `upd`: the pillar drawn at its growth. False when it did not run.
bool Draw(void* pillar);

}  // namespace ue_wrap::hexpillar
