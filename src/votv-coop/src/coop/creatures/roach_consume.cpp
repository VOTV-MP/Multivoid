// coop/creatures/roach_consume.cpp -- see coop/creatures/roach_consume.h.

#include "coop/creatures/roach_consume.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/hit_result.h"

#include <algorithm>
#include <atomic>

namespace coop::roach_consume {
namespace {

namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace E  = ue_wrap::engine;

UE_FACT_FN(kRowDeleteRoach, "roach_consume", L"cockroachMaster_C", L"deleteRoach", Declared);
constexpr int kWatchTag = 0x52434F4E;  // 'RCON'
constexpr const wchar_t* kHuskClass = L"prop_deadRoach_C";
constexpr float kHuskLifeS = 300.f;    // the lifespan dedt and tryCrush give it
// The snapshots an asked roach is left out of: past them the host has refused the ask.
constexpr int kRefusedAfter = 8;

struct FArrayRaw { void* Data; int32_t Num; int32_t Max; };

struct Asked {
    int ordinal;     // the roach's place in the host's snapshot
    int total;       // the host's count at that moment
    int snapshots;   // snapshots it was left out of
};

std::atomic<coop::net::Session*> g_session{nullptr};
void*    g_master = nullptr;     // the master the tracked roaches belong to
R::SlotId  g_masterIdx;
int32_t  g_offRoaches = -1;
int      g_hostTotal = 0;
std::vector<Mirrored> g_mirrored;
std::vector<Asked> g_asked;
std::vector<coop::net::RoachConsumedPayload> g_unsent;   // asks whose send was refused
bool     g_huskRefused = false;   // a husk's birth was refused and its roach's deleteRoach comes next
int      g_ownDeletes = 0;
uint32_t g_dAsksSent = 0;
ue_wrap::reflection::ParamOffset g_indexParam{L"IndexToRemove"};

bool MasterStands() { return g_master && R::IsLiveAt(g_master, g_masterIdx); }

bool Send(coop::net::Session& s, const coop::net::RoachConsumedPayload& p) {
    if (!s.SendReliable(coop::net::ReliableKind::RoachConsumed, &p, sizeof(p))) return false;
    ++g_dAsksSent;
    UE_LOGI("roach_consume: a roach was %s here, at (%.0f,%.0f,%.0f) in the host's snapshot -- asked of the host",
            p.husk ? "crushed" : "consumed", p.x, p.y, p.z);
    return true;
}

// The session of a client that is in one, else null.
coop::net::Session* ClientSession() {
    auto* s = g_session.load(std::memory_order_acquire);
    return s && s->connected() && s->role() == coop::net::Role::Client ? s : nullptr;
}

// deleteRoach's entry: roaches[IndexToRemove] is still the roach that is about to go.
SG::Verdict OnDeleteRoachPre(const SG::Call& call) {
    if (g_ownDeletes > 0 || call.object != g_master || !MasterStands() || !call.locals) return SG::Verdict::Run;
    const bool husk = g_huskRefused;
    g_huskRefused = false;
    coop::net::Session* const s = ClientSession();
    if (!s) return SG::Verdict::Run;
    // roach_ask_off: nothing is asked and nothing left out, the roach drill's red arm (stomp).
    static const bool askOff = coop::config::ResolveFlag(coop::config_registry::rows::roach_ask_off);
    if (askOff) return SG::Verdict::Run;
    const int32_t off = g_indexParam.Of(call.function);
    if (off < 0) return SG::Verdict::Run;
    const int32_t index = *reinterpret_cast<const int32_t*>(call.locals + off);
    const FArrayRaw* arr = reinterpret_cast<const FArrayRaw*>(static_cast<const uint8_t*>(g_master) + g_offRoaches);
    if (!arr->Data || index < 0 || index >= arr->Num) return SG::Verdict::Run;
    void* const comp = static_cast<void* const*>(arr->Data)[index];
    const auto it = std::find_if(g_mirrored.begin(), g_mirrored.end(), [comp](const Mirrored& m) {
        return m.comp == comp && R::IsLiveAt(m.comp, m.idx);
    });
    if (it == g_mirrored.end()) return SG::Verdict::Run;
    const coop::net::RoachConsumedPayload p{it->x, it->y, it->z, static_cast<uint8_t>(husk ? 1 : 0), {}};
    g_asked.push_back({it->ordinal, g_hostTotal, 0});
    g_mirrored.erase(it);
    if (!Send(*s, p)) g_unsent.push_back(p);
    return SG::Verdict::Run;
}

}  // namespace

void Install(coop::net::Session* session) {
    g_session.store(session, std::memory_order_release);
    // Install is re-entered every tick; a name watch refused once is refused for good.
    static bool watched = false;
    if (watched) return;
    watched = true;
    if (!SG::WatchName(kRowDeleteRoach, kWatchTag, &OnDeleteRoachPre, nullptr))
        UE_LOGE("roach_consume: the deleteRoach watch did not register -- a client's stomped or eaten roach is not asked "
                "of the host");
}

void Track(void* master, int32_t roachesOffset, std::vector<Mirrored>&& roaches, int hostTotal) {
    if (master != g_master) {
        g_asked.clear();
        g_unsent.clear();
    }
    g_master = master;
    g_masterIdx = R::SlotOf(master);
    g_offRoaches = roachesOffset;
    g_hostTotal = hostTotal;
    g_mirrored = std::move(roaches);
}

// The host handles the asks in their order, so a count that fell by n answers the first n, and each roach past an answered one
// moves up a place. A count that moved any other way (the host's own game) leaves nothing to go by, and all are forgotten.
void NoteSnapshot(int hostTotal) {
    while (!g_asked.empty() && g_asked.front().total > hostTotal) {
        const int gone = g_asked.front().ordinal;
        g_asked.erase(g_asked.begin());
        for (Asked& a : g_asked) {
            --a.total;
            if (a.ordinal > gone) --a.ordinal;
        }
    }
    g_asked.erase(std::remove_if(g_asked.begin(), g_asked.end(),
                                 [hostTotal](const Asked& a) {
                                     return a.total != hostTotal || a.snapshots >= kRefusedAfter;
                                 }),
                  g_asked.end());
    for (Asked& a : g_asked) ++a.snapshots;
}

bool LeftOut(int ordinal) {
    return std::any_of(g_asked.begin(), g_asked.end(), [ordinal](const Asked& a) { return a.ordinal == ordinal; });
}

void Retry() {
    if (g_unsent.empty()) return;
    coop::net::Session* const s = ClientSession();
    if (!s || !MasterStands()) {   // that world's roaches are gone with it
        g_unsent.clear();
        return;
    }
    g_unsent.erase(std::remove_if(g_unsent.begin(), g_unsent.end(),
                                  [s](const coop::net::RoachConsumedPayload& p) { return Send(*s, p); }),
                   g_unsent.end());
}

bool TakesHusk(void* cls, void* source) {
    if (!cls || !source || source != g_master || !R::NameEquals(R::NameOf(cls), kHuskClass) || !MasterStands()) return false;
    // roach_husk_off: the client's game leaves its own husk and the ask names none, the roach drill's red arm (stomp).
    static const bool huskOff = coop::config::ResolveFlag(coop::config_registry::rows::roach_husk_off);
    if (huskOff || !ClientSession()) return false;
    g_huskRefused = true;
    return true;
}

bool MakeHusk(void* comp) {
    ue_wrap::FVector at{}, scale{};
    ue_wrap::FRotator turn{};
    void* const cls = ue_wrap::object_index::ClassByName(kHuskClass);
    if (!cls || !E::TryGetComponentLocation(comp, at) || !E::TryGetComponentWorldRotation(comp, turn) ||
        !E::TryGetComponentWorldScale(comp, scale)) {
        UE_LOGW("roach_consume: a crushed roach leaves no husk (%s)", cls ? "its place was not read" : "the class is not loaded");
        return false;
    }
    void* const husk = E::BeginDeferredSpawn(cls, at, turn, /*collision=*/0, &scale);
    if (!husk || !E::FinishDeferredSpawn(husk, at, turn, &scale)) {
        UE_LOGW("roach_consume: a crushed roach leaves no husk (it did not spawn)");
        return false;
    }
    if (!E::SetActorLifeSpan(husk, kHuskLifeS)) UE_LOGW("roach_consume: a roach's husk took no lifespan");
    return true;
}

OwnDelete::OwnDelete() { ++g_ownDeletes; }
OwnDelete::~OwnDelete() { --g_ownDeletes; }

void Reset() {
    g_session.store(nullptr, std::memory_order_release);
    g_master = nullptr;
    g_masterIdx = {};
    g_hostTotal = 0;
    g_mirrored.clear();
    g_asked.clear();
    g_unsent.clear();
    g_huskRefused = false;
}

uint32_t DevAsksSent() { return g_dAsksSent; }

bool DevStomp(void* player) {
    if (!player || !MasterStands()) return false;
    void* const fn = R::FindFunction(R::ClassOf(g_master), L"steppedOn");
    if (!fn) return false;
    for (const Mirrored& m : g_mirrored) {
        if (!R::IsLiveAt(m.comp, m.idx)) continue;
        ue_wrap::FVector at{};
        if (!ue_wrap::engine::TryGetComponentLocation(m.comp, at)) return false;
        ue_wrap::ParamFrame step(fn);
        if (!step.valid() || !step.Set<void*>(L"player", player) ||
            !ue_wrap::hit_result::Write(step, L"hit", g_master, m.comp, at))
            return false;
        return ue_wrap::Call(g_master, step);
    }
    return false;
}

}  // namespace coop::roach_consume
