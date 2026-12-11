// coop/interactables/device_classes.cpp -- the claim classes of the enterable devices: one rule per kind of key that
// ue_wrap/desk/device_screen makes (it only produces keys). Every class claims as it did before the classes existed,
// with no cap and no age limit, except the desk, whose row the host may end: a peer whose claim the host ended is
// refused it again for a few seconds, so the desk's FSM-hold does not take it straight back.
// See coop/interactables/claim_classes.h.

#include "device_occupancy_internal.h"  // co-located private header (src tree, not include/)

#include "coop/interactables/claim_classes.h"

namespace coop::device_occupancy::device_classes {

void Register() {
    namespace C = coop::claim_classes;
    static bool registered = false;
    if (registered) return;
    registered = true;
    constexpr uint32_t kBound = C::kDefaultEndBoundSec;
    // The shared widgets: one key each.
    C::Register({L"desk", C::Match::Exact, 0, 0, kBound, 5});
    C::Register({L"radar", C::Match::Exact, 0, 0, kBound, 0});
    C::Register({L"reactor", C::Match::Exact, 0, 0, kBound, 0});
    C::Register({L"laptop", C::Match::Exact, 0, 0, kBound, 0});
    // The per-instance keys: a SAT console's panel, a transformer's and an arcade cabinet's position, a notebook's prop. A drawable
    // paper's `draw_` class is the paper kind's own (coop/object_content/kinds/paper_drawable.h: it carries the revision).
    C::Register({L"sat", C::Match::Prefix, 0, 0, kBound, 0});
    C::Register({L"tfm", C::Match::Prefix, 0, 0, kBound, 0});
    C::Register({L"arc", C::Match::Prefix, 0, 0, kBound, 0});
    C::Register({L"note", C::Match::Prefix, 0, 0, kBound, 0});
}

}  // namespace coop::device_occupancy::device_classes
