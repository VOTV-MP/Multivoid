// coop/world/zero_gravity.cpp -- see coop/world/zero_gravity.h.

#include "coop/world/zero_gravity.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/props/active_drive.h"          // NowMs
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_element_tracker.h"
#include "coop/world/zero_gravity_camera.h"
#include "coop/world/zero_gravity_show.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <unordered_set>
#include <vector>

namespace coop::zero_gravity {
namespace {

namespace R  = ue_wrap::reflection;
namespace PD = coop::prop_drive_host;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowCloak, "zero_gravity", L"trigger_agrav_C", L"cloak", Declared);
constexpr int kTag = 0x5A475256;   // 'ZGRV'

constexpr size_t   kMaxListed = 1024;
constexpr size_t   kPerTick   = 16;
constexpr uint64_t kSayMs     = 5000;

struct Listed {
    ue_wrap::CachedObjRef prop;
    uint32_t eid    = 0;
    bool     served = false;   // its first turn is over
};

// Quiet: no event. Running: the cloak is up. Ended: it is down, the rows are being let go.
enum class Phase : uint8_t { Quiet, Running, Ended };

std::atomic<coop::net::Session*> g_session{nullptr};
ue_wrap::CachedObjRef g_trigger;
std::vector<Listed> g_list;
size_t   g_turn   = 0;
Phase    g_phase  = Phase::Quiet;
bool     g_taken  = false;   // the running event's props are on the list
uint64_t g_saidMs = 0;
Seen     g_seen;             // [dev] the begins and ends, for the drill

bool HostSession() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->role() == coop::net::Role::Host;
}

void Reset() {
    g_list.clear();
    g_turn = 0;
    g_phase = Phase::Quiet;
    g_taken = false;
}

void OnWorldChanged() noexcept { Reset(); }

// The props the event gathered, added to what an earlier one left on the list. One with no element id has no copy on any
// peer and is left out.
void TakeProps() {
    void* const trigger = g_trigger.Get();
    if (!trigger) return;
    static const int32_t s_props = R::FindPropertyOffset(R::ClassOf(trigger), L"props");
    if (s_props < 0) {
        UE_LOGE("zero_gravity: the event has no list of its props in this build -- they float on the host alone");
        return;
    }
    std::unordered_set<void*> known;
    for (const Listed& e : g_list) known.insert(e.prop.Raw());
    const auto view = *reinterpret_cast<const ue_wrap::field_io::TArrayView*>(static_cast<uint8_t*>(trigger) + s_props);
    size_t unshared = 0, over = 0;
    for (int32_t i = 0; view.data && i < view.num; ++i) {
        void* const prop = reinterpret_cast<void* const*>(view.data)[i];
        if (!prop || !R::IsLive(prop) || !known.insert(prop).second) continue;
        const auto eid = coop::prop_element_tracker::GetPropElementIdForActor(prop);
        if (eid == coop::element::kInvalidId || eid == 0u) {
            ++unshared;
        } else if (g_list.size() >= kMaxListed) {
            ++over;
        } else {
            Listed& e = g_list.emplace_back();
            e.prop.Set(prop);
            e.eid = static_cast<uint32_t>(eid);
        }
    }
    UE_LOGI("zero_gravity: %d prop(s) gathered: %zu listed, %zu with no element id, %zu over the bound of %zu", view.num,
            g_list.size(), unshared, over, kMaxListed);
}

// The script calls cloak(true) just before it gathers its props and cloak(false) after it has given the last its gravity
// back.
sg::Verdict OnCloakPre(const sg::Call& call) {
    if (call.tag != kTag || !call.object || !call.locals || !HostSession()) return sg::Verdict::Run;
    static R::ParamOffset s_forward{L"forward"};
    const int32_t off = s_forward.Of(call.function);
    if (off < 0) return sg::Verdict::Run;
    const bool begins = call.locals[off] != 0;
    if (begins) {
        g_trigger.Set(call.object);
        g_taken = false;
        g_saidMs = coop::active_drive::NowMs();
        coop::zero_gravity_camera::ArmForGather(call.object);   // the script gathers right after this cloak
    }
    g_phase = begins ? Phase::Running : Phase::Ended;
    UE_LOGI("zero_gravity: the event %s (%zu prop(s) listed)", begins ? "began" : "ended", g_list.size());
    coop::zero_gravity_show::OnHostCloak(begins);
    ++(begins ? g_seen.begins : g_seen.ends);
    return sg::Verdict::Run;
}

// While the event runs, one entry's turn. The first takes a prop from a guest that was dragging it; after that a guest's
// row, a throw's, is left to run out. Asked again each round: a hand has let go of it, or the last guest's leaving closed
// the rows and another has come.
void Hold(Listed& e, void* prop) {
    if (!PD::InAHand(prop) && (!e.served || PD::ClientSyncerOf(e.eid) == 0))
        PD::Claim(prop, "zero gravity", PD::CoastCause::Event);
    e.served = true;
}

void HoldSome() {
    for (size_t todo = std::min(kPerTick, g_list.size()); todo > 0 && !g_list.empty(); --todo) {
        if (g_turn >= g_list.size()) g_turn = 0;
        Listed& e = g_list[g_turn];
        if (void* const prop = e.prop.Get()) {
            Hold(e, prop);
            ++g_turn;
        } else {
            e = g_list.back();
            g_list.pop_back();
        }
    }
}

// The event is over: each row coasts from here and ends where its prop comes to rest.
void LetGoSome() {
    for (size_t i = 0; i < kPerTick && !g_list.empty(); ++i) {
        if (void* const prop = g_list.back().prop.Get()) PD::Release(prop, PD::CoastCause::Event);
        g_list.pop_back();
    }
    if (!g_list.empty()) return;
    UE_LOGI("zero_gravity: every row of the event is let go");
    Reset();
}

void Say(uint64_t now) {
    if (now - g_saidMs < kSayMs) return;
    g_saidMs = now;
    size_t held = 0, coasting = 0;
    PD::RowsOfCause(PD::CoastCause::Event, held, coasting);
    UE_LOGI("zero_gravity: %zu prop(s) listed, %zu row(s) held, %zu coasting", g_list.size(), held, coasting);
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    coop::zero_gravity_show::Install(session);
    coop::zero_gravity_camera::Install();
    static const bool s_listening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldChanged);
    (void)s_listening;
    static bool s_tried = false;
    if (s_tried) return;
    s_tried = true;
    if (sg::WatchName(kRowCloak, kTag, &OnCloakPre, nullptr))
        UE_LOGI("zero_gravity: the watch on the event's cloak is registered");
    else
        UE_LOGE("zero_gravity: the watch on the event's cloak was refused -- its props float on the host alone");
}

void Tick() {
    coop::zero_gravity_camera::Disarm();   // the gather it was armed for is over by now, whatever came
    if (g_phase == Phase::Quiet || !HostSession()) return;
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::zero_gravity_off);   // the red arm
    if (s_off) return;
    if (g_phase == Phase::Ended) {
        LetGoSome();
        return;
    }
    // A guest still loading is served once its world is up; with none there is nobody to hold a row for.
    if (!g_session.load(std::memory_order_acquire)->AnyWorldReadyPeer()) return;
    if (!g_taken) {
        g_taken = true;
        TakeProps();
    }
    HoldSome();
    Say(coop::active_drive::NowMs());
}

Seen SeenCounts() { return g_seen; }

bool ReadGathered(std::vector<Gathered>& out) {
    out.clear();
    if (g_phase != Phase::Running || !g_taken) return false;
    for (const Listed& e : g_list)
        if (void* const prop = e.prop.Get()) out.push_back(Gathered{prop, e.eid});
    return true;
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) return;   // the event is the host's and runs on
    coop::zero_gravity_show::OnDisconnect();
    g_session.store(nullptr, std::memory_order_release);
    Reset();
}

}  // namespace coop::zero_gravity
