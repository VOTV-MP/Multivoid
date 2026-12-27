// coop/dev/object_overlay.h -- the data of the developer's object labels: what each nearby world object is, and where on the
// screen it stands, so that a misbehaving actor (a white-cube mirror, a falling wall, a local-only prop that never syncs)
// is identified with certainty instead of guessed at. In layers:
//   1. Names -- the class leaf plus the Aprop_C list_props Name row: 'cube' against 'cubicleP_0' tells a white cube.
//   2. Net identity -- the ElementId in hex, as the logs print it, wire mirror against local-owned, and the key suffix.
//      A label with NO eid is an UNTRACKED local-only actor, the kind that breaks cross-peer mirroring.
//   3. Physics -- live simulation against at-rest, plus the static, frozen and sleep save flags.
//   4. Health -- a class-chain float 'health' (and 'maxHealth'), else the prop's comp_physicsImpact pool. With this layer
//      on, the walk also admits ACharacter-lineage actors, the local player skipped, and grime decals.
//
// The `[dev] object_overlay*` rows are the state: whatever writes them, this module follows. ui/object_labels draws the
// snapshot. Off by default; off, a tick costs a compare. The 2 s refresh walks the object array, as prop.h FindNearest
// does, which only an explicit switch buys. Nothing here crosses the wire. GAME THREAD only.

#pragma once

#include "ue_wrap/core/slot_id.h"

#include <cstdint>

namespace coop::dev::object_overlay {

inline constexpr int kMaxLabels = 64;

// One projected label. Identity text is baked at refresh time (it is stable); position and fade are re-projected.
struct Label {
    float   x = 0.f;        // screen px (viewport pixels, top-left origin) -- anchor
    float   y = 0.f;
    float   dist = 0.f;     // cm from camera (the view derives the size scale)
    float   alpha = 0.f;    // distance fade 0..1 (0 => skip)
    uint8_t kind = 2;       // 0 = wire mirror, 1 = tracked local-owned, 2 = UNTRACKED
    char    line1[56] = {}; // names layer ('\0' when the layer is off)
    char    line2[56] = {}; // net-identity layer
    char    line3[40] = {}; // physics layer
    char    line4[24] = {}; // health layer ("hp 42/100"; live, rebuilt per projection)
    float   healthFrac = -1.f;  // cur/max 0..1 for the color ramp; -1 = no max known
    void*   actor = nullptr;    // the object it stands for
    ue_wrap::reflection::SlotId actorIdx;      // and that object's slot in the object array
};

struct Snapshot {
    bool     on = false;    // the overlay runs; false: there is nothing to show
    uint32_t serial = 0;    // moves at every publication
    uint32_t refresh = 0;   // the candidate rebuild this was projected from
    int      count = 0;
    Label    labels[kMaxLabels];
    char     status[112] = {};  // one-line summary (top-right) -- proves the overlay is
                                // ON even when nothing is in range / no player yet
};

// Harness pumps, next to nameplate::Update. Self-throttling: candidate refresh every ~2 s, projection every other
// tick (~30 Hz).
void Update();

// The snapshot Update built.
const Snapshot& Current();

// The object_overlay row, net.cheats with the developer keys, the host's grant for this machine and the mod's master
// switch.
bool IsEnabled();

}  // namespace coop::dev::object_overlay
