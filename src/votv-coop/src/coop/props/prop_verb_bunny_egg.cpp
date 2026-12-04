// coop/props/prop_verb_bunny_egg.cpp -- the prop verb lane's bunny egg (prop_easteregg_bunnyOwn_C).
//
// 0.9.0n prop_easteregg_bunnyOwn_C: its last bite (`eaten`) starts the easter bunny's anger, a bunnySpawner_C, if none
// runs. A client's last bite is the eater's own, so its `eaten` is refused there and asked of the host (no prop: the egg
// itself is gone with its last bite), whose spawner mints the angry bunny and the bunny its lasers, world actors every
// peer mirrors; the bunny hunts the host's player.

#include "prop_verb_internal.h"  // co-located private header

#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <cstdint>
#include <iterator>

namespace coop::prop_verb_sync::internal {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowBunnyEggEaten, "prop_verb_sync", L"prop_easteregg_bunnyOwn_C", L"eaten", Declared);
constexpr int kTagBunnyEgg = 0x5056534E;  // 'PVS'

constexpr const wchar_t* kSpawner = L"bunnySpawner_C";
constexpr uint8_t kOpBunnyEgg = 42;
// A spawner just minted may not be listed yet: a second egg this soon after starts none.
constexpr uint64_t kSpawnGapMs = 2000;

bool g_installed = false;
bool g_settled = false;
uint64_t g_spawnedAt = 0;  // HOST: when the last spawner started

bool SpawnerRuns() {
    for (void* o : R::FindObjectsByClass(kSpawner))
        if (o && R::IsLive(o) && !R::NameStartsWith(R::NameOf(o), L"Default__")) return true;
    return false;
}

// ---- the family's table entries ----

bool OwnsVerb(uint8_t op) { return op == kOpBunnyEgg; }
bool Targetless(uint8_t op) { return op == kOpBunnyEgg; }

// HOST: a client's egg eaten: the egg's own check, a spawner starts only when none runs. One already running is the
// bunny's anger as asked: nothing to refuse.
bool Judge(N::Session& s, uint8_t slot, void* /*prop: none*/, const N::PropVerbAskPayload& p) {
    if (p.arg[0] || p.arg[1] || p.arg[2]) { Refuse(s, slot, 0, Why::BadOp, nullptr); return true; }
    const uint64_t now = N::NowMs();
    if (SpawnerRuns() || (g_spawnedAt && now < g_spawnedAt + kSpawnGapMs)) {
        UE_LOGI("prop_verb: HOST slot %u's bunny egg eaten -- a bunny spawner runs already", static_cast<unsigned>(slot));
        return true;
    }
    void* const cls = ue_wrap::object_index::ClassByName(kSpawner);
    if (!cls || !E::SpawnActor(cls, ue_wrap::FVector{})) {
        UE_LOGW("prop_verb: HOST slot %u's bunny egg eaten -- the bunny spawner did not spawn", static_cast<unsigned>(slot));
        return true;
    }
    g_spawnedAt = now;
    ++CountsRef().ran;
    UE_LOGI("prop_verb: HOST slot %u's bunny egg eaten -- the bunny spawner started", static_cast<unsigned>(slot));
    return true;
}

// ---- the watches ----

// CLIENT: a bunny egg's last bite starts the bunny's anger on the host, not here.
sg::Verdict OnBunnyEggPre(const sg::Call&) {
    if (!Live()) return sg::Verdict::Run;
    Ask(nullptr, kOpBunnyEgg);
    return sg::Verdict::Cancel;
}

const Watch kWatches[] = {
    {&kRowBunnyEggEaten, kTagBunnyEgg, &OnBunnyEggPre, nullptr},
};
constexpr const wchar_t* kName = L"the bunny egg";

void Install() {
    if (g_installed) return;
    g_installed = true;
    InstallWatches(kWatches, std::size(kWatches), kName);
}

bool Settle() {
    if (!g_settled) g_settled = SettleWatches(kWatches, std::size(kWatches), kName);
    return g_settled;
}

void Reset() { g_spawnedAt = 0; }

}  // namespace

const Family kBunnyEgg{.name = kName,
                       .judge = &Judge,
                       .ownsVerb = &OwnsVerb,
                       .targetless = &Targetless,
                       .install = &Install,
                       .settle = &Settle,
                       .reset = &Reset};

}  // namespace coop::prop_verb_sync::internal
