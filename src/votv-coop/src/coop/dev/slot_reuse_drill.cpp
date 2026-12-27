// coop/dev/slot_reuse_drill.cpp -- see coop/dev/slot_reuse_drill.h.

#include "coop/dev/slot_reuse_drill.h"

#include "../props/prop_element_tracker_detail.h"  // the known set's own ask, and the marks red

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/element.h"
#include "coop/element/identity_create.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/object_spawn.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::dev::slot_reuse_drill {
namespace {

namespace R = ue_wrap::reflection;
namespace P = ue_wrap::profile;
namespace PT = coop::prop_element_tracker;
using coop::rig_verdict::Outcome;

constexpr const char* kTag = "slot-reuse";
constexpr int         kLeast = 64, kMost = 1024;  // objects made in one tick: another number each tick
constexpr uint64_t    kBoundMs = 180000;          // a world never ready, or no reuse at all, says INVALID after this; never a fail

struct Kept {
    R::SlotId                                 index;
    ue_wrap::CachedObjRef                   ref;
    std::unique_ptr<coop::element::Element> element;  // a host id of its own while it is kept, of no type a lane walks
};

bool     g_done = false;
uint64_t g_startAt = 0;
int      g_round = 0;
uint64_t g_made = 0, g_sameAddress = 0;
uint32_t g_random = 0x9E3779B9u;
std::unordered_map<void*, Kept> g_kept;  // the last object made at each address, dead or not yet

// The tracker's three marks of `obj` under `slot`, and their retire: each erases only the mark of that SlotId.
void MarkAll(void* obj, const std::wstring& key) {
    PT::MarkProcessedInit(obj);
    PT::MarkKnownKeyedProp(obj);
    PT::TrackActorKey(obj, key);
}

void Retire(void* obj, R::SlotId slot) {
    PT::UnmarkProcessedInit(obj, slot);
    PT::UnmarkKnownKeyedProp(obj, slot);
}

// Marks `obj` known under `slot`, and says whether it was new to the known set.
bool NoteKnown(void* obj, R::SlotId slot) {
    std::lock_guard<std::mutex> lk(PT::g_knownKeyedPropsMutex);
    return PT::NoteKnownKeyed(obj, slot);
}

bool KeyTracked(void* obj, R::SlotId slot) {
    std::vector<PT::TrackedKeyEntry> entries;
    PT::CollectTrackedKeyEntries(entries);
    for (const auto& e : entries)
        if (e.actor == obj && e.slot == slot) return true;
    return false;
}

void Finish(Outcome o, const char* what) {
    UE_LOGI("slot_reuse_drill: %llu objects made in %d ticks, %llu of them at the address of a dead one",
            static_cast<unsigned long long>(g_made), g_round, static_cast<unsigned long long>(g_sameAddress));
    coop::rig_verdict::Say(kTag, o, "%s", what);
    for (const auto& [obj, k] : g_kept) Retire(obj, k.index);  // no mark or key of the drill's stays
    g_kept.clear();
    g_done = true;
}

// An object nothing references, so the next purge takes it. Its outer is the class default object of the gameplay statics, which
// lives as long as the process.
void* MakeOne() {
    static void* const cls = R::FindClass(P::name::SoundAttenuationClass);
    static void* const outer = R::FindClassDefaultObject(P::name::GameplayStaticsClass);
    return ue_wrap::object_spawn::SpawnObject(cls, outer);
}

// False when the drill has ended.
bool Keep(void* obj, R::SlotId index) {
    Kept k;
    k.index = index;
    k.ref.Set(obj);
    k.element = std::make_unique<coop::element::Element>(coop::element::ElementType::Unknown);
    k.element->SetActor(obj, index);
    if (coop::element::Registry::Get().AllocHostId(k.element.get()) == coop::element::kInvalidId) {
        Finish(Outcome::Invalid, "the registry gave no id");
        return false;
    }
    if (!k.ref.Alive() || k.element->LiveActor() != obj) {
        Finish(Outcome::Fail, "a reference to an object just made, or an element's, says dead");
        return false;
    }
    MarkAll(obj, L"slot_reuse_drill_" + std::to_wstring(g_made));
    g_kept[obj] = std::move(k);
    return true;
}

// The tracker's marks of the dead object at the new one's address. Read by the address alone (the red) they are the new
// one's; with the cure it reads unmarked and new, and the dead one's retire leaves the marks the new one then makes.
// False when the drill has ended.
bool CheckMarks(void* obj, R::SlotId dead, R::SlotId born) {
    PT::g_marksAlone = true;
    const bool saidMarked = PT::HasProcessedInit(obj);
    const bool saidKnown = !NoteKnown(obj, born);
    PT::g_marksAlone = false;
    UE_LOGI("slot_reuse_drill: red, marks_alone: the new object reads %s and %s", saidMarked ? "marked" : "unmarked",
            saidKnown ? "known" : "new");
    Outcome outcome = Outcome::Fail;
    const char* fail = nullptr;
    if (!saidMarked || !saidKnown) {
        outcome = Outcome::Invalid;
        fail = "the marks red did not show the loss: the dead one's marks do not stand";
    } else if (PT::HasProcessedInit(obj)) {
        fail = "a new object at a dead one's address reads as processed";
    } else if (!NoteKnown(obj, born)) {
        fail = "the known set takes a new object for the dead one";
    } else {
        MarkAll(obj, L"slot_reuse_drill_born");
        Retire(obj, dead);
        if (!PT::HasProcessedInit(obj) || NoteKnown(obj, born) || !KeyTracked(obj, born))
            fail = "the dead one's retire took a mark of the new object's";
    }
    Retire(obj, born);
    if (!fail) return true;
    Finish(outcome, fail);
    return false;
}

// A tick's objects, each against the one kept at its address: that one is dead, since two objects cannot stand at one address. The
// engine hands freed addresses and freed slots out again from two lists of its own, and their order against each other holds from
// tick to tick while the numbers do; the number made changes each tick, so an address meets its old slot in the end.
void MakeAndCompare() {
    g_random = g_random * 1664525u + 1013904223u;
    const int count = kLeast + static_cast<int>((g_random >> 8) % (kMost - kLeast));
    ++g_round;
    for (int i = 0; i < count; ++i) {
        void* const obj = MakeOne();
        if (!obj) return Finish(Outcome::Invalid, "the engine made no object");
        ++g_made;
        const R::SlotId index = R::SlotOf(obj);
        const auto    it = g_kept.find(obj);
        if (it != g_kept.end()) ++g_sameAddress;
        if (it == g_kept.end() || it->second.index.index != index.index) {
            if (!Keep(obj, index)) return;
            continue;
        }
        Kept& k = it->second;
        const bool byIndex = R::ObjectAt(k.index.index) == obj && !(R::SlotFlags(k.index.index) & R::slot_flags::Dying);
        const bool bySlotId = R::IsLiveAt(obj, k.index);
        const bool byRef = k.ref.Alive() || k.ref.Get() != nullptr;
        const bool byElement = k.element->LiveActor() != nullptr;
        UE_LOGI("slot_reuse_drill: tick %d: object %d is born at the kept address %p in the kept slot %d: pointer and index "
                "say %s, the SlotId %s, the reference %s, the element %s", g_round, i, obj, k.index.index,
                byIndex ? "live" : "dead", bySlotId ? "live" : "dead", byRef ? "live" : "dead", byElement ? "live" : "dead");
        if (!byIndex) return Finish(Outcome::Invalid, "the pointer and index were not fooled: the case was not made");
        if (bySlotId) return Finish(Outcome::Fail, "the SlotId takes another object for the kept one");
        if (byRef) return Finish(Outcome::Fail, "the reference takes another object for the kept one");
        if (byElement) return Finish(Outcome::Fail, "the element takes another object for its actor");
        const coop::element::ElementId id = k.element->GetId();
        auto& registry = coop::element::Registry::Get();
        if (registry.EidForActor(obj) != coop::element::kInvalidId)
            return Finish(Outcome::Fail, "the registry gives the new object the dead one's id");
        if (!CheckMarks(obj, k.index, index)) return;
        // The red, in the same launch: the ask that compares the address alone says "bound", and a message to the id finds
        // nobody.
        coop::element::DebugSetAddressAlone(true);
        const bool saidBound = coop::element::CreateOrAdoptBuildingMirror(id, obj, L"", L"", 0);
        coop::element::DebugSetAddressAlone(false);
        const bool found = coop::element::LiveActorOfType(id, coop::element::ElementType::Unknown) != nullptr;
        UE_LOGI("slot_reuse_drill: red, the address alone: the row says %s and a message to it finds %s",
                saidBound ? "bound" : "not bound", found ? "an actor" : "nobody");
        if (!saidBound || found) return Finish(Outcome::Invalid, "the red did not show the loss: the drill cannot tell the cure");
        if (!coop::element::CreateOrAdoptBuildingMirror(id, obj, L"", L"", 0) ||
            coop::element::LiveActorOfType(id, coop::element::ElementType::Unknown) != obj || registry.EidForActor(obj) != id)
            return Finish(Outcome::Fail, "the row was asked to take the new object and does not hold it live under its id");
        return Finish(Outcome::Pass,
                      "another object at the kept address in the kept slot reads as dead and unmarked, and the row takes it "
                      "when asked");
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::slot_reuse_drill);
    if (!on || g_done || !session || !session->running() || session->role() != coop::net::Role::Host) return;
    const uint64_t now = ::GetTickCount64();
    if (!g_startAt) g_startAt = now;
    if (now - g_startAt > kBoundMs)
        return Finish(Outcome::Invalid, "no object was born in a kept slot at its address within the bound");
    if (!coop::players::Registry::Get().Local()) return;
    MakeAndCompare();
    if (!g_done) ue_wrap::engine::ForceGarbageCollection();
}

}  // namespace coop::dev::slot_reuse_drill
