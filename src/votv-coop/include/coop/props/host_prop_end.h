// coop/props/host_prop_end.h -- the host ends a prop that a guest's act ended: a granted take or use, a saw's cut, a
// sale. One way for all of them: the destroy runs as a judged destroy (remote_prop::DestroyJudged), which releases the drives and the host's own grab,
// drains a mirror row and tells the judged subscribers, and once the actor is dead its destroy goes to the peers. The
// destroy seam stays quiet for a judged destroy, so the send is made here. Gameplay layer (principle 7). Game thread, host.

#pragma once

#include "coop/net/protocol.h"
#include "ue_wrap/core/cached_obj_ref.h"

namespace coop::net { class Session; }

namespace coop::host_prop_end {

// The prop as its destroy names it, and the actor the name was read from, both taken while the prop is whole. A caller
// that names the prop by its eid alone leaves no key for a same-key sibling to answer to.
struct Ending {
    coop::net::PropDestroyPayload payload{};
    ue_wrap::CachedObjRef prop;
};

// Name `prop` by its key and its eid. Read while it is whole, before anything of the act touches it.
Ending Read(void* prop);

// End the prop for `senderSlot`'s act of `family`; when the act's own game call already ended it, its row is drained. Once
// the actor is dead its destroy goes to every peer but `skipSlot` (-1: none, so the asker's copy ends too). False when the
// prop still stands, and nothing is sent.
bool End(coop::net::Session& session, const Ending& ending, int senderSlot, coop::net::PropActFamily family,
         int skipSlot = -1);

}  // namespace coop::host_prop_end
