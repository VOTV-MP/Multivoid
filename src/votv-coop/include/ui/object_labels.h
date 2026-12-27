// ui/object_labels.h -- the developer's object labels as they are seen, in the game's own UMG: at each labelled object a dot
// with up to four lines beside it (class, net identity, physics, health), and the line of totals at the top right.
//
// coop::dev::object_overlay holds and projects the labels; this module draws them. One UserWidget on the viewport under the
// ping marks and the plates, built at the first thing to show, taken down when the overlay goes off and dropped with the
// world it was built in. Hidden under the pause menu and the join cover. GAME THREAD only.

#pragma once

#include "ue_wrap/core/slot_id.h"

#include <cstdint>

namespace ui::object_labels {

// Brings the widgets to the snapshot object_overlay::Update last published. Called from the frame tail right after it.
void Tick();

// [dev] What the drill reads, taken from the widgets: whether the widget is shown, how many label boxes are not collapsed,
// and one of them -- the nearest, or the one that stands for `actor`.
struct View {
    bool     shown = false;      // on the viewport and not collapsed
    int      labels = 0;
    void*    totals = nullptr;   // the totals line's text block
    void*    box = nullptr;      // the label asked for; null when none stands
    void*    text[4] = {};       // its four text blocks
    void*    actor = nullptr;    // the object it stands for
    ue_wrap::reflection::SlotId  actorIdx;      // and that object's slot in the object array
    uint32_t serial = 0;         // the snapshot the widgets were last brought to
};
View Look(const void* actor = nullptr);

// [dev] What Tick cost since ResetCost, over the calls that had a new snapshot to draw.
struct Cost {
    uint32_t updates = 0;
    double   meanMs = 0.0;
    double   worstMs = 0.0;
};
void ResetCost();
Cost ReadCost();

}  // namespace ui::object_labels
