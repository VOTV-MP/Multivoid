// harness/autotest/autotest_grime_class.cpp -- TEST-ONLY: the two grime twin arms that work on the save's own decals (config
// spill_drill = mixed_class and crack_twins; the compare and the fences are autotest_grime_fence.cpp, the dispatch
// autotest_grime_twin.cpp).
//
// mixed_class: the save holds places where decals of two classes lie within 2 cm of each other (a `grime_leaky_C` and a
// `grime_dyn_C` on the rig's save). The host sponges such a place, each class lowered by its own strength, and at the fence the
// client must hold, bound to each element, a decal of that element's class at its value. A bind taking the nearest decal of any
// class (the red, grime_bind_class_off) hands the host's leaky element the dyn decal.
//
// crack_twins: a fresh save holds two `grime_crack_C` at one location whose actor rotators differ and whose orientations differ
// (their quaternions' |dot| is 0.7071), so neither the place nor the class tells them apart. At the fence the client must hold the
// right crack for each element: |dot| of 0.9999 or more. With the client row grime_client_index_late both elements are pending
// until the hub's pass after the drain adds the cracks, so the arm also waits for that pass.

#include "autotest_grime_detail.h"   // co-located private header (src tree, not include/)

#include "harness/autotest/peer_signal.h"

#include "coop/interactables/grime_decal_client.h"
#include "coop/interactables/grime_decal_host.h"
#include "coop/interactables/grime_sync.h"
#include "coop/player/item_activate.h"   // HashClassName
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/grime.h"
#include "ue_wrap/engine/engine.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace harness::autotest::spill_drill {
namespace {

namespace E = ue_wrap::engine;
namespace G = ue_wrap::grime;
namespace GC = coop::grime_decal_client;
namespace GH = coop::grime_decal_host;
namespace R = ue_wrap::reflection;

constexpr float kPlaceCm = 2.f;          // two decals this near are one place of two classes
constexpr int kMixedStrokes = 3;         // mixed_class: strokes on the place before its one fence
constexpr int kPassBoundS = 60;          // crack_twins: the hub's pass after the drain
constexpr const wchar_t* kCrackCls = L"grime_crack_C";
// The twin cracks of the rig's fresh save, at one location: its float bits (gt4's measure, v9 3a).
constexpr uint32_t kCrackBits[3] = {0xC4D3E000u, 0xC2A00000u, 0x45D6B000u};

struct Seen {
    void* decal;
    ue_wrap::FVector at;
    uint32_t cls;
};

void Visit(void* ctx, void* d) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(d, at)) return;
    static_cast<std::vector<Seen>*>(ctx)->push_back({d, at, coop::item_activate::HashClassName(R::ClassNameOf(d).c_str())});
}

bool Within(const ue_wrap::FVector& a, const ue_wrap::FVector& b, float cm) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz <= cm * cm;
}

// The first place of the save where two decals of different classes lie within kPlaceCm, each an element of the host's, one of
// them cleanable: `spot` names the cleanable one (its class and place, which the sponge's strokes read), `at` the place. Game thread.
bool FindPlace(Row& spot, std::string& why) {
    if (!G::EnsureResolved()) {
        why = "the grime classes are not resolved";
        return false;
    }
    std::vector<Seen> all;
    G::ForEachDecal(&Visit, &all);
    bool unelemented = false;
    for (size_t i = 0; i < all.size(); ++i)
        for (size_t j = i + 1; j < all.size(); ++j) {
            if (all[i].cls == all[j].cls || !Within(all[i].at, all[j].at, kPlaceCm)) continue;
            if (GH::EidOf(all[i].decal) == coop::element::kInvalidId || GH::EidOf(all[j].decal) == coop::element::kInvalidId) {
                unelemented = true;
                continue;
            }
            for (const Seen* s : {&all[i], &all[j]}) {
                bool cleanable = false;
                if (!G::ReadIsCleanable(s->decal, cleanable) || !cleanable) continue;
                spot.cls = R::ClassNameOf(s->decal);
                spot.at = s->at;
                return true;
            }
        }
    why = unelemented ? "the only places of two classes hold a decal the host has not given an element"
                      : "the save holds no place where decals of two classes lie within 2 cm and one is cleanable";
    return false;
}

struct Around {
    ue_wrap::FVector at;
    std::vector<void*> out;
};

void VisitAround(void* ctx, void* d) {
    auto& a = *static_cast<Around*>(ctx);
    ue_wrap::FVector l{};
    if (E::TryGetActorLocation(d, l) && Within(l, a.at, kPlaceCm)) a.out.push_back(d);
}

// Every decal of any class within kPlaceCm of `at`. Game thread.
DecalsFn PlaceDecals(const ue_wrap::FVector& at) {
    return [at] {
        Around a{at, {}};
        G::ForEachDecal(&VisitAround, &a);
        return a.out;
    };
}

// The twin cracks: every live grime_crack_C at the known location's float bits. Game thread.
std::vector<void*> TwinCracks() {
    std::vector<void*> out;
    for (void* d : Decals(kCrackCls)) {
        ue_wrap::FVector at{};
        uint32_t bits[3] = {};
        if (!E::TryGetActorLocation(d, at)) continue;
        std::memcpy(&bits[0], &at.X, sizeof(uint32_t));
        std::memcpy(&bits[1], &at.Y, sizeof(uint32_t));
        std::memcpy(&bits[2], &at.Z, sizeof(uint32_t));
        if (bits[0] == kCrackBits[0] && bits[1] == kCrackBits[1] && bits[2] == kCrackBits[2]) out.push_back(d);
    }
    return out;
}

ue_wrap::FVector CrackPlace() {
    ue_wrap::FVector at{};
    std::memcpy(&at.X, &kCrackBits[0], sizeof(uint32_t));
    std::memcpy(&at.Y, &kCrackBits[1], sizeof(uint32_t));
    std::memcpy(&at.Z, &kCrackBits[2], sizeof(uint32_t));
    return at;
}

}  // namespace

void MixedClassHost() {
    const char* const arm = "mixed_class";
    if (!HostReady()) return;
    Row spot;
    std::string why;
    bool found = false;
    OnGameThread([&] { found = FindPlace(spot, why); });
    if (!found) {
        Invalid(arm, why);
        return;
    }
    UE_LOGI("spill-drill: mixed_class: a place of two classes at (%.3f %.3f %.3f), the sponge works on %ls", spot.at.X, spot.at.Y,
            spot.at.Z, spot.cls.c_str());
    if (!StageSponge(spot, why)) {
        Invalid(arm, why);
        return;
    }
    for (int i = 0; i < kMixedStrokes; ++i)
        if (!StrokeOnce(spot, why)) {
            Invalid(arm, why);
            return;
        }
    if (!HostAwaitArmed()) return;
    if (!HostFence(arm, 1, 0, spot.at, PlaceDecals(spot.at))) return;
    HostEnd(arm, "every decal within 2 cm of the place, of both classes, bound on the client of its class and value");
    UE_LOGI("spill-drill: DONE on host fails=%d", g_fails);
}

void MixedClassClient() {
    const char* const arm = "mixed_class";
    if (!ClientReady(arm)) return;
    ClientArmed();
    if (ClientLoop(arm, false, nullptr)) UE_LOGI("spill-drill: DONE on client fails=%d", g_fails);
}

void CrackTwinsHost() {
    const char* const arm = "crack_twins";
    if (!HostReady()) return;
    size_t cracks = 0;
    OnGameThread([&] { cracks = TwinCracks().size(); });
    if (cracks < 2) {
        Invalid(arm, "the save holds " + std::to_string(cracks) + " grime_crack_C at the known twin place, not 2");
        return;
    }
    if (!HostAwaitArmed()) return;
    if (!HostFence(arm, 1, 0, CrackPlace(), [] { return TwinCracks(); })) return;
    HostEnd(arm, "both cracks of the twin place bound on the client, each of its class, value and orientation");
    UE_LOGI("spill-drill: DONE on host fails=%d", g_fails);
}

void CrackTwinsClient() {
    const char* const arm = "crack_twins";
    if (!ClientReady(arm)) return;
    // The binds wait for a decal the hub adds. A pass that began after the drain was applied has completed when the full pass the
    // staging row asks for has (and the announce's, with no row), so the cracks are in the index by then.
    uint32_t seq = 0;
    OnGameThread([&] { GC::DrainDoneApplied(seq); });
    bool bound = false;
    if (!AwaitState("this client's scan hub to complete a pass that began after the host's drain was applied", kPassBoundS,
                    [&] { return coop::grime_sync::CompletedPassBegin() > seq; }, &bound)) {
        if (bound) Invalid(arm, "this client's scan hub completed no pass that began after the host's drain was applied");
        return;
    }
    ClientArmed();   // the host's fence begins after this word, so no marker word precedes the baseline
    if (ClientLoop(arm, true, nullptr)) UE_LOGI("spill-drill: DONE on client fails=%d", g_fails);
}

}  // namespace harness::autotest::spill_drill
