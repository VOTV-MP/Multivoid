// coop/dev/erie_drill_born.cpp -- the Erie drill's born-parked arm: is a guest's copy of an Erie born with its brain off.
// See coop/dev/erie_drill.h.
//
// The host lays five plain holds, whose begin plays mint five living Eries. At the client's fifth bound mirror each copy's
// `rep` is the class's default (its begin play would lower it through reduceRep), its begin play was refused once a mirror,
// and none of reduceRep, checkClip and stealing was asked for: each would be a refused entry had a timer called it.

#include "erie_drill_detail.h"

#include "coop/creatures/npc_mirror_brain.h"  // RefusedEntry
#include "coop/net/session.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/world/world_instances.h"

#include <cmath>

namespace coop::dev::erie_drill::detail {

namespace NB = coop::npc_mirror_brain;
namespace R  = ue_wrap::reflection;

namespace {

constexpr int kBorn = 5;
constexpr const wchar_t* kPlain = L"eriePlushLive_C";
// Offsets into eriePlushLive_C's ubergraph: its begin play, and the three bodies its begin play sets going.
constexpr int32_t kBeginPlay = 10529, kReduceRep = 20117, kCheckClip = 15735, kStealing = 13131;

enum class St { Start, Wait, Done };
St g_h = St::Start, g_c = St::Start;
Wait g_hostWait, g_clientWait;

void Judge() {
    void* found[64];
    const int got = ue_wrap::world_instances::Find(kPlain, found, 64);
    void* const cdo = R::FindClassDefaultObject(kPlain);
    if (got != kBorn || !cdo) return Invalid("%d plain living Eries stand here, not %d, or their class has no default", got, kBorn);
    const float born = FloatOf(cdo, L"rep");
    for (int i = 0; i < got; ++i) {
        const float rep = FloatOf(found[i], L"rep");
        if (std::fabs(rep - born) > 0.01f)
            return Fail("a mirror's rep is %.1f, not its class's %.1f: its begin play ran before the mark", rep, born);
    }
    const uint32_t began = NB::RefusedEntry(kPlain, kBeginPlay);
    if (began < kBorn) return Fail("the mirrors' begin play was refused %u time(s), not once for each of %d", began, kBorn);
    const uint32_t lower = NB::RefusedEntry(kPlain, kReduceRep), clip = NB::RefusedEntry(kPlain, kCheckClip),
                   steal = NB::RefusedEntry(kPlain, kStealing);
    if (lower || clip || steal)
        return Fail("a mirror asked for a body its begin play would set going: reduceRep %u, checkClip %u, stealing %u", lower,
                    clip, steal);
    Pass("five mirrors stand parked from birth: rep at the class's, begin play refused, none of the three bodies asked for");
}

}  // namespace

void BornHostTick(coop::net::Session& s) {
    switch (g_h) {
    case St::Start:
        if (!HostMayStart(s)) return;
        if (CountLiving().all > 0) return Invalid("the host's world already holds an Erie");
        for (int i = 0; i < kBorn; ++i)
            if (!LayPropAt(L"prop_erieHold_C", kAheadCm, 120.f * static_cast<float>(i - kBorn / 2)))
                return Invalid("an Erie hold did not spawn");
        Fact("laid %d Erie holds ahead", kBorn);
        g_h = St::Wait;
        g_hostWait.Start();
        return;
    case St::Wait:
        g_hostWait.Late("the client never said its verdict", kBoundMs * 2);
        return;
    case St::Done:
        return;
    }
}

void BornClientTick(coop::net::Session&) {
    switch (g_c) {
    case St::Start:
        if (!ClientMayStart()) return;
        g_c = St::Wait;
        g_clientWait.Start();
        return;
    case St::Wait: {
        const Counted n = CountLiving();
        if (n.all - n.unnamed < kBorn) {
            g_clientWait.Late("five of the host's Eries never stood here as mirrors", kBoundMs * 2);
            return;
        }
        g_c = St::Done;
        Judge();
        return;
    }
    case St::Done:
        return;
    }
}

}  // namespace coop::dev::erie_drill::detail
