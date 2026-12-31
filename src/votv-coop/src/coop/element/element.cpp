// coop/element/element.cpp -- Element ctor/dtor.
//
// An Element is allocated with kInvalidId; the owning subsystem then calls Registry::AllocHostId(e)
// on the host side, or Registry::AllocLocalId(e) on the local-peer-only path, BEFORE first use. The
// destructor releases the id back to the free stack.
//
// This is a deliberate divergence from MTA, whose CClientEntity ctor takes an ElementID so the ctor
// itself registers. Allocating after construction keeps the Element type free of any
// role-awareness: the subsystem, which knows its role, chooses the range to allocate from.
//
// See coop/element/element.h for the public interface.

#include "coop/element/element.h"

#include "coop/element/object_scan_hub.h"
#include "coop/element/registry.h"
#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/core/reflection.h"

#include <atomic>

namespace coop::element {

// Static-destruction-order safety: the Element owner containers -- the MirrorManager<T>::Instance()
// singletons (Player / Npc / Prop) plus any remaining namespace-scope owners -- are function-local
// or namespace-scope statics whose teardown order relative to the Registry singleton (also a Meyers
// static-local) is not guaranteed. If an owner drains AFTER the Registry is destroyed, the Element
// destructor would call Registry::Get().FreeId() / UnregisterMirror() on torn-down storage. This
// latch flips when the Registry singleton is about to be destroyed (set by Registry's destructor)
// so subsequent ~Element() calls skip the Registry call rather than use freed memory -- safe in
// either teardown order.
std::atomic<bool> g_registryShuttingDown{false};

void NotifyRegistryShuttingDown() {
    g_registryShuttingDown.store(true, std::memory_order_release);
}

Element::Element(ElementType type) : m_type(type) {
    // No Registry call -- the subsystem allocates explicitly after construction.
    // m_id stays kInvalidId until then.
}

const char* ElementTypeName(ElementType type) {
    switch (type) {
    case ElementType::Player:     return "player";
    case ElementType::Prop:       return "prop";
    case ElementType::Npc:        return "npc";
    case ElementType::Kerfur:     return "kerfur";
    case ElementType::WorldActor: return "world-actor";
    case ElementType::Building:   return "building";
    case ElementType::Decal:      return "decal";
    default:                      return "unknown";
    }
}

// Slot-validated actor read; see the header comment.
void* Element::LiveActor() const {
    return ue_wrap::reflection::IsLiveAt(m_actor, m_slot) ? m_actor : nullptr;
}

// Maintains the Registry's unified actor->eid reverse alongside the local
// fields, so Registry::EidForActor stays consistent with the live binding.
// Non-inline (vs the header) because it must reach the (incomplete-in-header)
// Registry. Called at every bind/rebind/clear across all element types.
void Element::SetActor(void* a, ue_wrap::reflection::SlotId slot) {
    void* const old = m_actor;
    const int32_t oldSerial = m_slot.serial;
    m_actor = a;
    m_slot  = slot;
    // A new actor at the old one's address differs by its serial alone.
    if (m_id != kInvalidId && (old != a || oldSerial != m_slot.serial) &&
        !g_registryShuttingDown.load(std::memory_order_acquire)) {
        Registry::Get().NoteActorRebind(m_id, old, a, m_slot);
    }
    // A creature's child actor is keyed by the creature's element id (portable_identity), and an index reads a key again
    // only at a full pass: one is asked for as a kerfur, whose camera an index holds, takes its actor. The request is a
    // flag the next pass start takes, so many binds are one pass, and a mirror bound here is registered by then.
    if (m_type == ElementType::Npc && a && (old != a || oldSerial != m_slot.serial) && ue_wrap::kerfur::IsKerfurActor(a))
        scan_hub::RequestFullPass();
}

Element::~Element() {
    if (m_id == kInvalidId) return;
    // Static-destruction-order safety: skip Registry calls if the Registry has
    // already been torn down. The OS reclaims memory on process exit.
    if (g_registryShuttingDown.load(std::memory_order_acquire)) return;
    // Drop our actor from the unified reverse before releasing the id.
    if (m_actor) Registry::Get().NoteActorRebind(m_id, m_actor, nullptr, {});
    // Mirrors borrowed the id from the host's allocation space; releasing the
    // id back to the local free stack would corrupt it with foreign entries
    // over a long session. UnregisterMirror just clears m_byId[id].
    if (m_mirror) Registry::Get().UnregisterMirror(m_id);
    else          Registry::Get().FreeId(m_id);
}

}  // namespace coop::element
