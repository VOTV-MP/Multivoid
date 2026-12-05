// coop/props/prop_act_fire.cpp -- see coop/props/prop_act_fire.h: the watches that keep a peer's copy from running its own fire.

#include "coop/props/prop_act_fire.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/element/registry.h"
#include "coop/props/prop_act_state.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/world/spawn_authority.h"
#include "coop/world/world_actor_fire.h"

#include "ue_wrap/actors/prop_fire.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <vector>

namespace coop::prop_act_fire {
namespace {

namespace EL = coop::element;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowTick, "prop_act_fire", L"comp_flammable_C", L"ReceiveTick", Declared);
UE_FACT_FN(kRowSpread, "prop_act_fire", L"comp_flammable_C", L"spreadFire", Declared);
UE_FACT_FN(kRowIgniteS, "prop_act_fire", L"comp_flammable_C", L"ignite_s", Declared);
UE_FACT_FN(kRowExtinguish, "prop_act_fire", L"comp_flammable_C", L"extinguish", Declared);
// The torch's own light: its `burning` is written, then `upd` shows it (ignite and extinguishFire both end there).
UE_FACT_FN(kRowTorchUpd, "prop_act_fire", L"prop_torch_C", L"upd", Declared);

constexpr int kTagTick = 0x50414601, kTagSpread = 0x50414602, kTagIgniteS = 0x50414603, kTagExtinguish = 0x50414604, kTagTorchUpd = 0x50414605;   // "PAF" 1..5

Counts g_counts;
bool g_said[4] = {};
bool g_registered = false;
bool g_settled = false;
int  g_refused = 0;   // watches the gate refused at registration: they have no table entry to settle on

R::InstanceOffset s_owner(L"owner");

// The red of the fire drill (the CLIENT): never set. A peer's copy runs its own fire, so the drill must say FAIL at the first copy
// tick or spread that runs.
bool ClientRunsOn() {
    static const bool s = coop::config::ResolveFlag(coop::config_registry::rows::fire_client_runs_on);
    return s;
}

// Whether the component's owner is one whose fire the host carries: a Prop element (the fire aspect) or a ground fire (fire_C, which
// the world-actor lane births and destroys). One pointer read, then the registry's reverse. Any other owner (an NPC, a kerfur, a
// building, a decal, the toilet, the chip pile, eriePlush, a player) keeps the game's own local fire: no lane carries it.
bool OwnerCarriesFire(void* comp) {
    const int32_t off = comp ? s_owner.Of(comp) : -1;
    void* const owner = off >= 0 ? *reinterpret_cast<void**>(static_cast<char*>(comp) + off) : nullptr;
    if (!owner) return false;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(owner);
    const EL::Element* const el = eid != EL::kInvalidId ? EL::Registry::Get().Get(eid) : nullptr;
    if (!el) return false;
    if (el->GetType() == EL::ElementType::Prop) return true;
    return el->GetType() == EL::ElementType::WorldActor && coop::world_actor_fire::IsFireClass(R::ClassOf(owner));
}

int g_applying = 0;   // the aspect's own write is running: the owner's ignite or extinguishFire reaches the component

// CLIENT: a copy of the host's prop or ground fire runs no fire of its own, except inside the aspect's write: the role is tested
// first, since the tick's PRE fires per burning component each interval. A component whose owner is neither (a toilet, a chip pile,
// an NPC, a decal, a player) is the game's own, a named gap.
sg::Verdict PrePeer(const sg::Call& c, unsigned& count, bool& said, const char* what) {
    if (g_applying > 0 || !coop::spawn_authority::IsActiveClientSession() || !OwnerCarriesFire(c.object))
        return sg::Verdict::Run;
    if (ClientRunsOn()) {   // the drill's red arm: the body the copy would have been refused runs, and the drill sees it counted
        ++g_counts.ranOn;
        return sg::Verdict::Run;
    }
    ++count;
    if (!said) {
        said = true;
        UE_LOGI("prop_act_fire: CLIENT a copy's own %s is cancelled (the host's fire is shown; said once)", what);
    }
    return sg::Verdict::Cancel;
}

sg::Verdict PreTick(const sg::Call& c) { return PrePeer(c, g_counts.tickCancelled, g_said[0], "fire tick"); }
sg::Verdict PreSpread(const sg::Call& c) { return PrePeer(c, g_counts.spreadCancelled, g_said[1], "spread"); }
sg::Verdict PreIgniteS(const sg::Call& c) { return PrePeer(c, g_counts.igniteCancelled, g_said[2], "ignite"); }
sg::Verdict PreExtinguish(const sg::Call& c) { return PrePeer(c, g_counts.extinguishCancelled, g_said[3], "extinguish"); }

// HOST: a flammable lit or put out whose owner is a prop element: the state engine tells every client when the fire differs from what
// it last told (the component's own `isBurning`, 0 once it is gone).
void PostFlammable(const sg::Call& c) {
    void* const owner = ue_wrap::prop::FlammableOwner(c.object);
    if (IsPropElement(owner)) coop::prop_act_state::Changed(owner, kFireKind);
}

// HOST: a torch's `burning` changed (`upd` follows each write): the aspect tells it, as a flame component's would.
void PostTorch(const sg::Call& c) {
    if (IsPropElement(c.object)) coop::prop_act_state::Changed(c.object, kFireKind);
}

// ---- the host's births: a prop that was lit before its element existed is told once ----

std::mutex g_bornMutex;
std::vector<uint32_t> g_born;    // filled by the callback under the mutex
std::vector<uint32_t> g_taken;   // the game thread's copy: swapped with g_born, so both keep their capacity
std::atomic<size_t> g_bornPending{0};
bool g_bornSubscribed = false;

// MarkPropElement's callback, which may run off the game thread (its own comment: "this can run on a worker"): the eid is queued and
// nothing else is read here, since the fire is read on the game thread. A prop's `ignite_s` POST tells nothing while the prop has no
// element, so this is the one place its fire is found. The queue grows and is drained whole, so no birth is dropped.
void OnExpressed(void* /*actor*/, EL::ElementId eid) {
    std::lock_guard<std::mutex> lk(g_bornMutex);
    g_born.push_back(static_cast<uint32_t>(eid));
    g_bornPending.store(g_born.size(), std::memory_order_release);
}

// HOST (Changed is a no-op elsewhere): each prop born since the last tick that already burns is told.
void DrainBorn() {
    if (g_bornPending.load(std::memory_order_acquire) == 0) return;
    {
        std::lock_guard<std::mutex> lk(g_bornMutex);
        g_taken.swap(g_born);
        g_born.clear();
        g_bornPending.store(0, std::memory_order_release);
    }
    for (const uint32_t eid : g_taken) {
        void* const prop = EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop);
        if (prop && ue_wrap::prop::PropBurning(prop)) coop::prop_act_state::Changed(prop, kFireKind);
    }
    g_taken.clear();
}

struct WatchDef {
    const ue_wrap::facts::Function* row;
    int tag;
    sg::PreFn pre;
    sg::PostFn post;
};
constexpr WatchDef kWatches[] = {
    {&kRowTick, kTagTick, &PreTick, nullptr},
    {&kRowSpread, kTagSpread, &PreSpread, nullptr},
    {&kRowIgniteS, kTagIgniteS, &PreIgniteS, &PostFlammable},
    {&kRowExtinguish, kTagExtinguish, &PreExtinguish, &PostFlammable},
    {&kRowTorchUpd, kTagTorchUpd, nullptr, &PostTorch},
};
constexpr int kWatchCount = static_cast<int>(sizeof(kWatches) / sizeof(kWatches[0]));

}  // namespace

Counts Read() { return g_counts; }

bool IsPropElement(void* actor) {
    const EL::ElementId eid = actor ? EL::Registry::Get().EidForActor(actor) : EL::kInvalidId;
    const EL::Element* const el = eid != EL::kInvalidId ? EL::Registry::Get().Get(eid) : nullptr;
    return el && el->GetType() == EL::ElementType::Prop;
}

bool Applying() { return g_applying > 0; }
ApplyScope::ApplyScope() { ++g_applying; }
ApplyScope::~ApplyScope() { --g_applying; }

void Install() {
    if (g_registered) return;
    g_registered = true;
    g_bornSubscribed = coop::prop_element_tracker::SubscribeHostPropExpressed(&OnExpressed);
    if (!g_bornSubscribed)
        UE_LOGE("prop_act_fire: the prop lane's subscriber table is full -- a prop that burns before its element exists is told at its next change");
    for (const WatchDef& w : kWatches)
        if (!sg::WatchName(*w.row, w.tag, w.pre, w.post)) {
            ++g_refused;
            UE_LOGE("prop_act_fire: the script-body gate refused the watch on %ls::%ls -- a peer's copy of that fire stays its own",
                    w.row->Class() ? w.row->Class() : L"*", w.row->Name());
        }
}

void Tick() {
    DrainBorn();
    if (g_settled || !g_registered) return;
    sg::ResolvePendingNames();
    int live = 0, settled = 0;
    for (const WatchDef& w : kWatches) {
        if (sg::NameWatchLive(*w.row, w.tag)) ++live;
        if (sg::NameWatchSettled(*w.row, w.tag)) ++settled;
    }
    // A refused watch is settled dead: it has no table entry, so it is neither live nor settled there.
    if (live == kWatchCount) {
        g_settled = true;
        UE_LOGI("prop_act_fire: the fire watches are live (the flammable's tick, spread, ignite and extinguish, the torch's upd)");
    } else if (settled + g_refused == kWatchCount) {
        g_settled = true;
        UE_LOGE("prop_act_fire: %d of %d fire watches are dead and %d were refused -- a peer's copy runs that part of its own fire",
                kWatchCount - live - g_refused, kWatchCount, g_refused);
    }
}

void OnDisconnect() {
    if (g_counts.tickCancelled || g_counts.spreadCancelled || g_counts.igniteCancelled || g_counts.extinguishCancelled)
        UE_LOGI("prop_act_fire: session end -- cancelled on a copy: tick %u, spread %u, ignite %u, extinguish %u", g_counts.tickCancelled,
                g_counts.spreadCancelled, g_counts.igniteCancelled, g_counts.extinguishCancelled);
    g_counts = Counts{};
    for (bool& said : g_said) said = false;
    std::lock_guard<std::mutex> lk(g_bornMutex);
    g_born.clear();
    g_bornPending.store(0, std::memory_order_release);
}

}  // namespace coop::prop_act_fire
