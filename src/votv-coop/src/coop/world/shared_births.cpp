// coop/world/shared_births.cpp -- see coop/world/shared_births.h.

#include "coop/world/shared_births.h"

#include "coop/cheats/birth_press.h"
#include "coop/creatures/creature_class.h"  // IsCreature
#include "coop/creatures/furfur_toilet.h"   // a refused toilet's Furfur asks the host
#include "coop/creatures/roach_consume.h"   // TakesHusk
#include "coop/dev/births_red.h"            // [dev] the drill's red arms
#include "coop/dev/furfur_red.h"            // [dev] reds: the dreamer's row, the toilet's own birth
#include "coop/dev/murderfur_red.h"         // [dev] red: a grave copy bears
#include "coop/dev/sleep_events_red.h"      // [dev] red: a guest bears the sleep events' actors
#include "coop/dev/rng_roll_census.h"       // channel (a): the guest's deferred spawns the rule leaves alone
#include "coop/player/level_visit.h"        // InVisitedMap
#include "coop/props/prop_echo_suppress.h"  // InMirrorSpawnScope
#include "coop/world/madness_sync.h"        // IsCopy
#include "coop/world/greenfire_sync.h"      // IsEndingCopy
#include "coop/world/spawn_authority.h"     // IsActiveClientSession
#include "coop/world/world_actor_sync.h"    // IsListed
#include "ue_wrap/core/class_ready.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/greenfire.h"        // its class name: a copy's ending
#include "ue_wrap/world/world_instances.h"  // IsActorClass

#include <cstdint>
#include <cstring>
#include <iterator>
#include <unordered_map>

namespace coop::shared_births {
namespace {

namespace GT = ue_wrap::game_thread;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace UH = ue_wrap::ufunction_hook;

UE_FACT_FN(kRowBeginDeferred, "shared_births", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass", Declared);

// The births that are one player's own, each told by the class of the object whose code bears it, the class born and, where
// that object bears it elsewhere too, the calling function. Each runs for one machine's own player: its camera, its sleep
// roll, its punch, its hands, its bed, its seat.
struct Each {
    const wchar_t* source;
    const wchar_t* born;
    const wchar_t* within;  // null: from any of the source's code
    Own            own;
};
// The creatures' rows come first: red `table` (coop/dev/births_red) reads them alone.
constexpr size_t kCreatureRows = 4;
constexpr Each kEach[] = {
    {L"treehouse_C", L"arirSlapper_C", nullptr, Own::EachPlayers},
    {L"mainGamemode_C", L"arirSlapper_C", L"ExecuteUbergraph_mainGamemode", Own::EachPlayers},  // the wake
    {L"slapperSummoner_C", L"arirSlapper_C", nullptr, Own::EachPlayers},                       // a stolen thing's component
    {L"wolfgangEggs_C", L"antibreather_C", nullptr, Own::EachAndShared},                       // the punch in the main cave
    // A guest's own shot or throw, held on its machine until the host's own is confirmed (coop/shots/shot_hosted).
    {L"prop_funGun_fireballgun_C", L"fireball_C", nullptr, Own::EachAndShared},
    {L"prop_plunger_C", L"plungerProjectile_C", nullptr, Own::EachAndShared},
    {L"prop_erieHold_evil_C", L"erieDrag_C", nullptr, Own::EachAndShared},  // its last hit; a thrown hold's is the host's
    // A guest's own cigarette burns its own bed. A nest it breaks, or a bottle no key names (coop/props/container_break
    // breaks the others on the host), goes in its game alone, so what they bear would be nobody's. A swarm stings its own
    // machine's player only.
    {L"cig_C", L"fire_C", nullptr, Own::EachAndShared},
    {L"prop_bombBottle_C", L"fire_C", nullptr, Own::EachAndShared},
    {L"prop_beebox_C", L"waspSwarm_C", nullptr, Own::EachAndShared},  // the host's apply of a guest's honey bears none
    {L"prop_waspnest_C", L"waspSwarm_C", nullptr, Own::EachAndShared},
    {L"prop_waspnest_bee_C", L"waspSwarm_C", nullptr, Own::EachAndShared},
    // The dreamer a Furfur bears when the player it haunts sees it fade: the host's own Furfur's is the host's alone.
    {L"wendussy_C", L"wendigoDreamer_C", nullptr, Own::EachPlayers},
};

int32_t g_classOff = -1;  // ActorClass in the call's parameters
int32_t g_xformOff = -1;  // SpawnTransform: the point a guest's refused press chose
bool    g_hooked = false;

// The guest's refusals by the born class's name, packed; each is said at its 1st, 2nd, 4th, 8th... Game thread.
std::unordered_map<uint64_t, uint32_t> g_refused;
uint32_t g_refusedTotal = 0;  // every refusal, game thread

bool SameName(const R::FName& a, const R::FName& b) {
    return b.ComparisonIndex != 0 && a.ComparisonIndex == b.ComparisonIndex && a.Number == b.Number;
}

// A client's copy of these bears nothing, for the host's own bears what it leaves, and that crosses on the prop, spill and
// creature lanes. A murder kerfur's grave copy climbs to its end, a kerfur and a dirt hole; a corpse in a locker lets loose
// remains fall and stains the floor; a green fire copy at its last touch leaves its stone and blasts
// (coop/world/greenfire_sync); the combat event's copy bears its guns.
bool BornByAHostsCopy(void* source) {
    if (!source) return false;
    if (coop::madness_sync::IsCopy(source)) return true;
    static R::FName s_grave{}, s_corpse{}, s_fire{};
    if (s_grave.ComparisonIndex == 0) s_grave = ue_wrap::fname_utils::StringToFName(L"murderKerfuroDig_C");
    if (s_corpse.ComparisonIndex == 0) s_corpse = ue_wrap::fname_utils::StringToFName(L"lockerCorpse_C");
    if (s_fire.ComparisonIndex == 0) s_fire = ue_wrap::fname_utils::StringToFName(ue_wrap::greenfire::kClass);
    const R::FName& by = R::NameOf(R::ClassOf(source));
    if (SameName(by, s_fire) || SameName(by, s_corpse)) return true;
    return SameName(by, s_grave) && !coop::dev::murderfur_red::Is(coop::dev::murderfur_red::Red::Birth);
}

// What the host's snapshot brings to a joiner: a guest's save load of these is refused like any other birth, so its world
// holds no twin beside the host's. The chop is not saved.
constexpr const wchar_t* kHostBrings[] = {L"eriePlushLive_C", L"eriePlushLive_evil_C", L"eriePlushLive_good_C",
                                          L"erieDrag_C",      L"erieDrag_evil_C",      L"erieDrag_good_C",
                                          L"erieRise_C",      L"snowman_C",          L"hexpillar_C",
                                          L"holeBottom_C",    L"firetank_C",         L"ufoAlienDropper_C",   L"saltpile_C", L"ominousBunny_C"};

// What the host alone holds: each waits for a sleeper's wake or nightmare (coop/world/sleep_events), or is the horde the
// host's thirteenth Halloween pumpkin bears, or the spawner of the angry bunny an eaten Easter egg brings, and a guest's
// copy would answer it a second time. A guest's game bears none of them, whoever bears it, the save load and the eventer
// included. They are not shared births, so the host's enrolment takes none of them.
constexpr const wchar_t* kHostsAlone[] = {L"bedEvent_C", L"event_arirTreehouseSleep_C", L"dreamer_C",
                                          L"dreamer_dreambase_C", L"zombieHordeController_C", L"bunnySpawner_C"};

template <size_t N>
bool NamedIn(void* cls, const wchar_t* const (&names)[N]) {
    if (!cls) return false;
    const R::FName& born = R::NameOf(cls);
    for (const wchar_t* name : names)
        if (R::NameEquals(born, name)) return true;
    return false;
}

// The save load bears the saved followers from these two functions of the gamemode, and the join adopts them.
bool IsSaveLoad(void* function) {
    if (!function) return false;
    const R::FName& name = R::NameOf(function);
    if (!R::NameEquals(name, L"loadObjects") && !R::NameEquals(name, L"loadTriggers")) return false;
    void* cls = R::OuterOf(function);
    return cls && R::NameEquals(R::NameOf(cls), L"mainGamemode_C");
}

// A source in a visited map: the actor itself, or a component's owner. Any other source is in none.
bool SourceIsVisited(void* source) {
    if (!source || !coop::level_visit::Visiting()) return false;
    void* actor = source;
    if (!ue_wrap::world_instances::IsActorClass(R::ClassOf(actor))) {
        actor = R::OuterOf(source);
        if (!actor || !ue_wrap::world_instances::IsActorClass(R::ClassOf(actor))) return false;
    }
    return coop::level_visit::InVisitedMap(actor);
}

uint64_t KeyOf(const R::FName& name) {
    return (static_cast<uint64_t>(static_cast<uint32_t>(name.ComparisonIndex)) << 32) |
           static_cast<uint32_t>(name.Number);
}

void CountRefusal(void* cls, void* source) {
    const R::FName& name = R::NameOf(cls);
    const uint32_t n = ++g_refused[KeyOf(name)];
    ++g_refusedTotal;
    if ((n & (n - 1)) != 0) return;
    UE_LOGI("shared-births: client-refuse '%ls' (source '%ls', call #%u)", R::ToString(name).c_str(),
            source ? R::ToString(R::NameOf(R::ClassOf(source))).c_str() : L"none", n);
}

// Counts a guest's refused birth, tells the press or the toilet that asked for it, and cancels it.
SG::Verdict RefuseBirth(void* cls, void* source, const uint8_t* parms, const UH::CallerFrame& frame) {
    CountRefusal(cls, source);
    ue_wrap::FTransform at;
    if (g_xformOff >= 0) std::memcpy(&at, parms + g_xformOff, sizeof(at));
    coop::cheats::birth_press::OnRefusedBirth(cls, source, frame, g_xformOff >= 0 ? &at : nullptr);
    coop::furfur_toilet::OnRefusedBirth(cls, source);
    return SG::Verdict::Cancel;
}

SG::Verdict OnBirth(void* /*context*/, void* source, const uint8_t* parms) {
    if (coop::dev::births_red::GuestBears()) return SG::Verdict::Run;
    void* const cls = *reinterpret_cast<void* const*>(parms + g_classOff);
    if (coop::greenfire_sync::IsEndingCopy(source)) {  // before the session test: its ending outlives the session
        CountRefusal(cls, source);
        return SG::Verdict::Cancel;
    }
    if (!coop::spawn_authority::IsActiveClientSession()) return SG::Verdict::Run;
    const bool mirror = coop::prop_echo_suppress::InMirrorSpawnScope();
    // Before the class filter, which lets every prop through.
    if (BornByAHostsCopy(source) || coop::roach_consume::TakesHusk(cls, source)) {
        CountRefusal(cls, source);
        return SG::Verdict::Cancel;
    }
    if (NamedIn(cls, kHostsAlone) &&  // before IsShared, which is false for them
        !coop::dev::sleep_events_red::Is(coop::dev::sleep_events_red::Red::CopyOn)) {
        if (mirror || SourceIsVisited(source)) return SG::Verdict::Run;
        return RefuseBirth(cls, source, parms, UH::CurrentCallerFrame());
    }
    if (!IsShared(cls)) {
        // Our own mirror spawns are left out of the census, or they would inflate what it counts.
        if (!mirror) coop::dev::rng_roll_census::NotePassThrough(cls, /*isHostRole=*/false);
        return SG::Verdict::Run;
    }
    if (mirror) return SG::Verdict::Run;
    const UH::CallerFrame frame = UH::CurrentCallerFrame();
    const bool saveLoad = !coop::dev::births_red::LoadStruck() && IsSaveLoad(frame.function) &&
                          (coop::dev::births_red::BringsStruck() || !NamedIn(cls, kHostBrings));
    if (saveLoad || SourceIsVisited(source) || OwnOf(source, cls, frame) != Own::Hosts)
        return SG::Verdict::Run;
    return RefuseBirth(cls, source, parms, frame);
}

// A posted task of the group's ready: GameplayStatics is listed, so the row resolves or never will.
void InstallHook() {
    if (g_hooked) return;
    const ue_wrap::facts::Resolved fn = ue_wrap::facts::Resolve(kRowBeginDeferred);
    g_classOff = fn ? R::FindParamOffset(fn.Fn(), L"ActorClass") : -1;
    g_xformOff = fn ? R::FindParamOffset(fn.Fn(), L"SpawnTransform") : -1;
    if (g_classOff >= 0 && UH::InstallPreHook(fn, &OnBirth, /*armed=*/true)) {
        g_hooked = true;
        UE_LOGI("shared-births: the guest's refusal is live on BeginDeferredActorSpawnFromClass");
    } else {
        UE_LOGE("shared-births: BeginDeferredActorSpawnFromClass is not hooked (the row, its ActorClass or the hook was "
                "refused) -- a guest's game bears creatures and world actors of its own");
    }
}

// The class is listed in the index's drain, where nothing is created: the install is posted.
bool OnStaticsReady(void* /*ctx*/, void* const* /*classes*/) {
    GT::Post([] { InstallHook(); });
    return true;
}

}  // namespace

bool IsShared(void* cls) {
    return cls && (coop::creature_class::IsCreature(cls) || coop::world_actor_sync::IsListed(cls));
}

Own OwnOf(void* source, void* cls, const UH::CallerFrame& frame) {
    if (!source) return Own::Hosts;
    const R::FName& born = R::NameOf(cls);
    const size_t rows = coop::dev::births_red::TableStruck() ? kCreatureRows : std::size(kEach);
    namespace FR = coop::dev::furfur_red;
    if (FR::Is(FR::Red::ToiletOwn) && R::NameEquals(born, L"wendussy_C") &&
        R::NameEquals(R::NameOf(R::ClassOf(source)), L"toilet_C"))
        return Own::EachPlayers;  // [dev] red: the guest's own toilet bears
    const bool noDreamer = FR::Is(FR::Red::DreamRowOff);
    for (size_t i = 0; i < rows; ++i) {
        const Each& e = kEach[i];
        if (noDreamer && R::NameEquals(born, L"wendigoDreamer_C")) break;  // [dev] red: the dreamer's row is not there
        if (!R::NameEquals(born, e.born) || !R::NameEquals(R::NameOf(R::ClassOf(source)), e.source)) continue;
        if (!e.within || (frame.function && R::NameEquals(R::NameOf(frame.function), e.within))) return e.own;
    }
    return Own::Hosts;
}

void Install() {
    static ue_wrap::class_ready::Group* s_group = nullptr;
    static const wchar_t* const kNames[] = {L"GameplayStatics"};
    if (!s_group) s_group = ue_wrap::class_ready::Watch(kNames, 1, &OnStaticsReady, nullptr, nullptr);
}

uint32_t RefusalTotal() { return g_refusedTotal; }

uint32_t RefusalsOf(const wchar_t* className) {
    const auto it = g_refused.find(KeyOf(ue_wrap::fname_utils::StringToFName(className)));
    return it == g_refused.end() ? 0 : it->second;
}

}  // namespace coop::shared_births
