// coop/props/hung_props.cpp -- see coop/props/hung_props.h.

#include "coop/props/hung_props.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/player/roster.h"
#include "coop/props/hung_list.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_element_tracker.h"
#include "ue_wrap/actors/nail.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_attach.h"  // ReadActorRootBodyAwake

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace coop::hung_props {
namespace {

namespace HL = coop::hung_list;
namespace PD = coop::prop_drive_host;
namespace NL = ue_wrap::nail;

constexpr uint64_t kReadMs    = 250;   // the pace of the wake read, and how many hanging props one read asks
constexpr size_t   kReadAtOnce = 32;
constexpr size_t   kWokenAtOnce = 12;   // rows woken props may hold at once: a pair that never sleeps keeps its own
constexpr uint64_t kOweMs = 60000;   // a row still not opened after this long is given up: the prop has no id or is held

struct Owed {
    ue_wrap::CachedObjRef ref;
    uint64_t              sinceMs;
    const char*           why;   // a literal
};
std::vector<Owed> g_owed;
bool     g_nailsOwed  = false;   // a joiner's world came up and the nails could not be listed yet
uint64_t g_nextReadMs = 0;

void Owe(void* actor, const char* why) {
    for (Owed& o : g_owed) {
        if (o.ref.Get() != actor) continue;
        o.sinceMs = ::GetTickCount64();   // asked again, for another joiner
        return;
    }
    Owed o{{}, ::GetTickCount64(), why};
    o.ref.Set(actor);
    g_owed.push_back(o);
}

void OweNailed(void*, void* nail) {
    void* a = nullptr;
    void* b = nullptr;
    if (!NL::EndActors(nail, a, b)) return;
    if (!(a && b && ue_wrap::prop::IsDescendantOfProp(a) && ue_wrap::prop::IsDescendantOfProp(b))) return;
    for (void* const end : {a, b == a ? nullptr : b}) {
        if (!HL::Follows(end)) continue;
        HL::NotePinned(end);
        Owe(end, "pinned, for a joiner");
    }
}

HL::After OweNoted(void* actor, bool moved, bool /*pinned*/) {
    if (!moved) Owe(actor, "hanging, for a joiner");
    return HL::After::Stays;   // Read sees to what was moved
}

bool WokenRoom() {
    size_t claimed = 0, coasting = 0;
    PD::RowsOfCause(PD::CoastCause::Woken, claimed, coasting);
    return claimed + coasting < kWokenAtOnce && PD::JoinSlotFree();
}

// The host's prop hangs while its body sleeps. One that wakes -- its nail is pulled, a thing hits it -- moves on the host alone,
// since the copies sleep: it is followed until it sleeps again. One that rests somewhere else is owed a row, whose End carries
// that place, for its whole move may lie between two reads; not pinned, it hangs no more.
HL::After Read(void* actor, bool moved, bool pinned) {
    if (PD::IsDriven(actor) || PD::InAHand(actor)) return HL::After::Stays;
    if (ue_wrap::engine::ReadActorRootBodyAwake(actor) == 1) {
        if (coop::prop_element_tracker::GetPropElementIdForActor(actor) != coop::element::kInvalidId && WokenRoom())
            PD::Coast(actor, "a hanging prop woke", PD::CoastCause::Woken);
        return HL::After::Stays;
    }
    if (!moved) return HL::After::Stays;
    Owe(actor, "a hanging prop moved");
    return pinned ? HL::After::NotedHere : HL::After::Forgotten;
}

void ReadWoken(uint64_t now) {
    if (now < g_nextReadMs) return;
    g_nextReadMs = now + kReadMs;
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::hung_wake_off);   // the red arm
    if (!s_off) HL::Visit(&Read, kReadAtOnce);
}

}  // namespace

void OnNailed(void* nail) {
    void* a = nullptr;
    void* b = nullptr;
    if (!HL::Enabled() || !nail || !coop::roster::LocalIsHost() || !NL::EndActors(nail, a, b)) return;
    HL::NotePinned(a);   // Read sees to it when the nail wakes or moves one; NotePinned refuses what is no prop
    HL::NotePinned(b);
}

void OnPeerWorldReady() {
    UE_ASSERT_GAME_THREAD("hung_props::OnPeerWorldReady");
    if (!HL::Enabled()) return;
    const size_t before = g_owed.size();
    g_nailsOwed = !NL::ForEachLiveNail(&OweNailed, nullptr);
    HL::Visit(&OweNoted, SIZE_MAX);
    if (g_owed.size() > before)
        UE_LOGI("hung_props: a joiner's world is up: %zu hanging prop(s) followed again", g_owed.size() - before);
}

void Tick(bool connected) {
    const uint64_t now = ::GetTickCount64();
    if (connected) ReadWoken(now);   // a host alone has no copy to move
    if (g_nailsOwed) g_nailsOwed = !NL::ForEachLiveNail(&OweNailed, nullptr);
    if (g_owed.empty()) return;
    for (size_t i = 0; i < g_owed.size();) {
        void* const actor = g_owed[i].ref.Get();
        const bool late = now - g_owed[i].sinceMs > kOweMs;
        const bool done = !actor || late || PD::IsDriven(actor);
        if (actor && late) UE_LOGW("hung_props: no row for a hanging prop in %llu s (%s): it is followed no more for this ask",
                                   static_cast<unsigned long long>(kOweMs / 1000), g_owed[i].why);
        if (!done) {
            // No id yet, in a hand (its release speaks for it) or no room under the cap: the next tick asks again.
            if (coop::prop_element_tracker::GetPropElementIdForActor(actor) == coop::element::kInvalidId ||
                PD::InAHand(actor) || !PD::JoinSlotFree() || !PD::Coast(actor, g_owed[i].why)) {
                ++i;
                continue;
            }
        }
        g_owed.erase(g_owed.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void OnDisconnect() {
    g_owed.clear();
    g_nailsOwed = false;
}

}  // namespace coop::hung_props
