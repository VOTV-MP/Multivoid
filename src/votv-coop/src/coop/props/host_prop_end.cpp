// coop/props/host_prop_end.cpp -- see coop/props/host_prop_end.h.

#include "coop/props/host_prop_end.h"

#include "coop/creatures/kerfur_entity.h"  // ReleaseKerfurForEid: a kerfur prop's record ends with it
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/props/remote_prop.h"

#include "ue_wrap/actors/prop.h"

#include <string>

namespace coop::host_prop_end {

Ending Read(void* prop) {
    Ending e;
    e.prop.Set(prop);
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(prop);
    e.payload.elementId = eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(prop);
    if (key != L"None") coop::net::WireKeyFromString(key, e.payload.key);
    return e;
}

bool End(coop::net::Session& session, const Ending& ending, int senderSlot, coop::net::PropActFamily family, int skipSlot) {
    if (void* const actor = ending.prop.Get()) {
        coop::remote_prop::DestroyJudged(ending.payload, senderSlot, family);
        if (ending.prop.Is(actor)) return false;
    } else {
        // Already ended by the act's own call. No judged destroy: with the actor gone, its key would find a sibling that
        // shares it.
        coop::remote_prop::UnregisterPropMirror(ending.payload.elementId);
    }
    coop::kerfur_entity::ReleaseKerfurForEid(ending.payload.elementId);
    session.SendReliable(coop::net::ReliableKind::PropDestroy, &ending.payload, sizeof(ending.payload), skipSlot);
    return true;
}

}  // namespace coop::host_prop_end
