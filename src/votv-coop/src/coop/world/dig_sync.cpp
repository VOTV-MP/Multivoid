// coop/world/dig_sync.cpp -- see coop/world/dig_sync.h.
//
// 0.9.0n. undergroundGarbageSpawner_C::Timer: around the location of its gamemode's mainPlayer, a random point in its
// spawnRadius traced to the landscape, a dirthole_item_C spawned there with a weighted-random item name and `time` 600.
// mainPlayer_C's shovel montage notify (OnNotifyBegin_810D..., notify `dig`) traces the arm to the ground and, on sand,
// dirt, gravel or grass, spawns a dirthole_C there with `mattype` (sand 2, gravel 1, else 0). dirthole_C::ReceiveBeginPlay
// is the reveal alone: the dirthole_item_C within 40 cm of it gives up its item (its actor moved up and pulled out, or a
// prop spawned from its name or class), the save's treasure count goes up and the buried item is destroyed. A hole has
// no save. Its playerUsedOn with a held dirt ball destroys the ball and the hole (with another item, buries it); its box's
// begin overlap with a dirt ball, or a garbage clump of one kind, does the same.

#include "coop/world/dig_sync.h"

#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace coop::dig_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace sg = ue_wrap::script_gate;
namespace CR = ue_wrap::class_resolve;

UE_FACT_FN(kRowTimer, "dig_sync", L"undergroundGarbageSpawner_C", L"Timer", Declared);
UE_FACT_FN(kRowDigNotify, "dig_sync", L"mainPlayer_C", L"OnNotifyBegin_810D1C624C726801D77BDDB22791052F", Declared);
UE_FACT_FN(kRowHoleBegin, "dig_sync", L"dirthole_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagTimer = 0x44494731;   // 'DIG1'
constexpr int kTagNotify = 0x44494732;  // 'DIG2'
constexpr int kTagHole = 0x44494733;    // 'DIG3'
UE_FACT_FN(kRowHoleTouch, "dig_sync", L"dirthole_C",
           L"BndEvt__box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature", Declared);
constexpr int kTagTouch = 0x44494734;   // 'DIG4'
constexpr float kFillReachCm = 1000.f;

constexpr float kReachCm = 500.f;
constexpr uint64_t kGapMs = 300;

N::Session* g_session = nullptr;
bool g_watched = false, g_settled = false;
int g_inDig = 0;          // this peer's player's dig notify is running
bool g_extraRun = false;  // HOST: the spawner's run it makes around a client
uint64_t g_lastAt[N::kMaxPeers] = {};
uint32_t g_refusedTimers = 0, g_extraRuns = 0, g_asked = 0, g_dug = 0, g_refused = 0, g_revealsRefused = 0;

struct Dig {
    void* hole;
    ue_wrap::FVector at;
    ue_wrap::FRotator rot;
    int32_t ground;
};
std::vector<Dig> g_digs;   // CLIENT: holes its player dug, to ask of the host and take away

// A hole the host named: HOST its own (`sent` once the clients have heard of it), CLIENT its copy.
struct Hole {
    ue_wrap::CachedObjRef ref;
    N::DigHolePayload p{};
    bool sent = false;
};
std::unordered_map<uint32_t, Hole> g_holes;
std::vector<void*> g_newHoles;  // HOST: holes whose begin play ran since the last tick
uint32_t g_nextId = 1;
bool g_ready[N::kMaxPeers] = {};
bool g_showing = false;         // CLIENT: a copy of the host's hole is being made
uint32_t g_holesSent = 0, g_holesShown = 0, g_holesGone = 0, g_fills = 0, g_touchesRefused = 0;

bool IsHost() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }
bool IsClient() { return g_session && g_session->running() && g_session->role() == N::Role::Client; }

void* Body(int slot) {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    void* const body = rp && rp->valid() ? rp->GetActor() : nullptr;
    return body && R::IsLive(body) ? body : nullptr;
}

int32_t* IntField(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off >= 0 ? reinterpret_cast<int32_t*>(static_cast<char*>(obj) + off) : nullptr;
}

// HOST: a dirt hole dug at `at`, as the shovel's notify spawns one: its ground set before its begin play, whose reveal
// runs here.
void* SpawnHole(const ue_wrap::FVector& at, const ue_wrap::FRotator& rot, int32_t ground) {
    void* const cls = CR::ResolveClass(L"dirthole_C", CR::AnyFamily(), CR::Load::Immediate).cls;
    void* const hole = cls ? E::BeginDeferredSpawn(cls, at, rot) : nullptr;
    if (!hole) return nullptr;
    if (int32_t* const m = IntField(hole, L"mattype")) *m = ground;
    if (!E::FinishDeferredSpawn(hole, at, rot)) {
        E::DestroyActor(hole);
        return nullptr;
    }
    return hole;
}

void SendAsk(const ue_wrap::FVector& at, const ue_wrap::FRotator& rot, int32_t ground) {
    N::DigAskPayload p{};
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    p.pitch = rot.Pitch;
    p.yaw = rot.Yaw;
    p.roll = rot.Roll;
    p.ground = ground;
    if (g_session->SendReliable(N::ReliableKind::DigAsk, &p, sizeof(p)) && ++g_asked <= 4)
        UE_LOGI("dig_sync: CLIENT dug at (%.0f,%.0f,%.0f) -- asked of the host", at.X, at.Y, at.Z);
}

// CLIENT: the spawner buries the host's loot alone.
sg::Verdict OnTimerPre(const sg::Call& c) {
    if (c.tag != kTagTimer || !IsClient()) return sg::Verdict::Run;
    if (++g_refusedTimers <= 2) UE_LOGI("dig_sync: CLIENT its underground spawner refused -- the host buries the loot");
    return sg::Verdict::Cancel;
}

// HOST: its own run done, the same run around each client's body, so loot still comes around every player.
void OnTimerPost(const sg::Call& c) {
    if (c.tag != kTagTimer || !IsHost() || g_extraRun || !c.object || !g_session->connected()) return;
    void* const gm = [&]() -> void* {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(c.object), L"gamemode");
        void* v = nullptr;
        if (off >= 0) std::memcpy(&v, static_cast<const char*>(c.object) + off, sizeof(v));
        return v && R::IsLive(v) ? v : nullptr;
    }();
    const int32_t offMain = gm ? R::FindPropertyOffset(R::ClassOf(gm), L"mainPlayer") : -1;
    void* const timer = R::FindDispatchFunctionCached(R::ClassOf(c.object), L"Timer");
    if (offMain < 0 || !timer) return;
    void** const main = reinterpret_cast<void**>(static_cast<char*>(gm) + offMain);
    void* const own = *main;
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        void* const body = g_session->IsSlotWorldReady(slot) ? Body(slot) : nullptr;
        if (!body) continue;
        *main = body;
        ue_wrap::ParamFrame f(timer);
        g_extraRun = true;
        if (f.valid()) ue_wrap::Call(c.object, f);
        g_extraRun = false;
        *main = own;
        ++g_extraRuns;
    }
}

sg::Verdict OnDigNotifyPre(const sg::Call& c) {
    if (c.tag == kTagNotify) ++g_inDig;
    return sg::Verdict::Run;
}
void OnDigNotifyPost(const sg::Call& c) {
    if (c.tag == kTagNotify && g_inDig > 0) --g_inDig;
}

// CLIENT: a hole's reveal is the host's. One its own player dug goes to the host, and is taken away here. HOST: every
// hole of its own is named to the clients, but a sus hole's own (a child actor of susDirtHole_C, which comes and goes
// with it on the fixture lane): named, it stood twice on every client.
sg::Verdict OnHoleBeginPre(const sg::Call& c) {
    if (c.tag != kTagHole || !c.object) return sg::Verdict::Run;
    if (IsHost()) {
        if (g_newHoles.size() < 64 && !R::NameStartsWith(R::NameOf(c.object), L"ChildActor_"))
            g_newHoles.push_back(c.object);
        return sg::Verdict::Run;
    }
    if (!IsClient()) return sg::Verdict::Run;
    ++g_revealsRefused;
    if (g_inDig > 0 && !g_showing && g_digs.size() < 16) {
        Dig d{c.object, {}, {}, 0};
        E::TryGetActorLocation(c.object, d.at);
        E::TryGetActorRotation(c.object, d.rot);
        if (const int32_t* const m = IntField(c.object, L"mattype")) d.ground = *m;
        g_digs.push_back(d);
    }
    return sg::Verdict::Cancel;
}

// CLIENT: a dirt ball's touch of a hole's copy is refused; the host's ball fills the host's hole.
sg::Verdict OnHoleTouchPre(const sg::Call& c) {
    if (c.tag != kTagTouch || !IsClient()) return sg::Verdict::Run;
    ++g_touchesRefused;
    return sg::Verdict::Cancel;
}

N::DigHolePayload Describe(uint32_t id, void* hole) {
    N::DigHolePayload p{};
    p.id = id;
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    E::TryGetActorLocation(hole, at);
    E::TryGetActorRotation(hole, rot);
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    p.pitch = rot.Pitch;
    p.yaw = rot.Yaw;
    p.roll = rot.Roll;
    if (const int32_t* const m = IntField(hole, L"mattype")) p.ground = static_cast<uint8_t>(*m & 0xff);
    return p;
}

// HOST: new holes named, gone ones named gone, and every hole named to a client whose world just came ready.
void HostTick() {
    for (void* h : g_newHoles) {
        if (!h || !R::IsLive(h)) continue;
        const uint32_t id = g_nextId++;
        Hole& e = g_holes[id];
        e.ref.Set(h);
        e.p = Describe(id, h);
    }
    g_newHoles.clear();
    const bool on = g_session->connected();
    for (int slot = 1; slot < static_cast<int>(N::kMaxPeers); ++slot) {
        const bool ready = on && g_session->IsSlotWorldReady(slot);
        if (ready && !g_ready[slot])
            for (auto& e : g_holes)
                if (e.second.sent && e.second.ref.Get())
                    g_session->SendReliableToSlot(slot, N::ReliableKind::DigHole, &e.second.p, sizeof(e.second.p));
        g_ready[slot] = ready;
    }
    for (auto it = g_holes.begin(); it != g_holes.end();) {
        Hole& e = it->second;
        if (!e.ref.Get()) {
            if (e.sent && on) {
                N::DigHolePayload p = e.p;
                p.op = 1;
                g_session->SendReliable(N::ReliableKind::DigHole, &p, sizeof(p));
                ++g_holesGone;
            }
            it = g_holes.erase(it);
            continue;
        }
        if (!e.sent && on) {
            e.sent = true;
            g_session->SendReliable(N::ReliableKind::DigHole, &e.p, sizeof(e.p));
            if (++g_holesSent <= 4)
                UE_LOGI("dig_sync: HOST hole %u at (%.0f,%.0f,%.0f) named to the clients", it->first, e.p.x, e.p.y, e.p.z);
        }
        ++it;
    }
}

// CLIENT: a copy its player filled by hand (gone here, not by the host's word) is sent to the host.
void ClientTick() {
    for (auto it = g_holes.begin(); it != g_holes.end();) {
        if (it->second.ref.Get()) {
            ++it;
            continue;
        }
        N::DigHolePayload p = it->second.p;
        p.op = 1;
        if (g_session->SendReliable(N::ReliableKind::DigHole, &p, sizeof(p)) && ++g_fills <= 4)
            UE_LOGI("dig_sync: CLIENT filled the host's hole %u -- asked of the host", p.id);
        it = g_holes.erase(it);
    }
}

}  // namespace

void Install(N::Session* session) {
    g_session = session;
    if (g_watched) return;
    g_watched = true;
    if (!sg::WatchName(kRowTimer, kTagTimer, &OnTimerPre, &OnTimerPost) ||
        !sg::WatchName(kRowDigNotify, kTagNotify, &OnDigNotifyPre, &OnDigNotifyPost) ||
        !sg::WatchName(kRowHoleBegin, kTagHole, &OnHoleBeginPre, nullptr) ||
        !sg::WatchName(kRowHoleTouch, kTagTouch, &OnHoleTouchPre, nullptr))
        UE_LOGE("dig_sync: a watch on the spawner, the dig or the hole was refused");
}

void Tick() {
    if (g_watched && !g_settled) {
        sg::ResolvePendingNames();
        if (sg::NameWatchSettled(kRowTimer, kTagTimer) && sg::NameWatchSettled(kRowDigNotify, kTagNotify) &&
            sg::NameWatchSettled(kRowHoleBegin, kTagHole)) {
            g_settled = true;
            const bool live = sg::NameWatchLive(kRowTimer, kTagTimer) && sg::NameWatchLive(kRowDigNotify, kTagNotify) &&
                              sg::NameWatchLive(kRowHoleBegin, kTagHole);
            if (live) UE_LOGI("dig_sync: the watches on the underground spawner, the dig and the hole are live");
            else UE_LOGE("dig_sync: a dig watch is not live (spawner %d, dig %d, hole %d) -- buried loot or digs stay on "
                         "one machine", sg::NameWatchLive(kRowTimer, kTagTimer) ? 1 : 0,
                         sg::NameWatchLive(kRowDigNotify, kTagNotify) ? 1 : 0,
                         sg::NameWatchLive(kRowHoleBegin, kTagHole) ? 1 : 0);
        }
    }
    if (IsHost()) HostTick();
    else if (IsClient() && g_session->connected()) ClientTick();
    if (g_digs.empty()) return;
    std::vector<Dig> digs;
    digs.swap(g_digs);
    if (!IsClient() || !g_session->connected()) return;
    for (const Dig& d : digs) {
        SendAsk(d.at, d.rot, d.ground);
        if (d.hole && R::IsLive(d.hole)) E::DestroyActor(d.hole);   // the host's hole comes in its place
    }
}

void OnAsk(int senderSlot, const N::DigAskPayload& p) {
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers)) return;
    const ue_wrap::FVector at{p.x, p.y, p.z};
    const ue_wrap::FRotator rot{p.pitch, p.yaw, p.roll};
    void* const body = Body(senderSlot);
    ue_wrap::FVector by{};
    const bool reach = body && E::TryGetActorLocation(body, by) &&
                       (at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z) <=
                           kReachCm * kReachCm;
    const uint64_t now = ::GetTickCount64();
    const bool soon = g_lastAt[senderSlot] && now < g_lastAt[senderSlot] + kGapMs;
    if (!reach || soon || p.ground < 0 || p.ground > 2) {
        if (++g_refused <= 4)
            UE_LOGW("dig_sync: HOST slot %d's dig at (%.0f,%.0f,%.0f) refused (%s)", senderSlot, at.X, at.Y, at.Z,
                    !reach ? "not within reach" : soon ? "too soon" : "an unknown ground");
        return;
    }
    g_lastAt[senderSlot] = now;
    void* const hole = SpawnHole(at, rot, p.ground);
    if (hole) ++g_dug;
    if (g_dug <= 4) UE_LOGI("dig_sync: HOST dug slot %d's hole at (%.0f,%.0f,%.0f) (%p)", senderSlot, at.X, at.Y, at.Z, hole);
}

void OnHole(int senderSlot, const N::DigHolePayload& p) {
    if (IsClient() && senderSlot == 0) {
        auto it = g_holes.find(p.id);
        if (p.op == 1) {
            if (it == g_holes.end()) return;
            void* const h = it->second.ref.Get();
            g_holes.erase(it);
            if (h) E::DestroyActor(h);
            ++g_holesGone;
            return;
        }
        if (p.op != 0 || p.ground > 2 || (it != g_holes.end() && it->second.ref.Get())) return;
        g_showing = true;
        void* const h = SpawnHole({p.x, p.y, p.z}, {p.pitch, p.yaw, p.roll}, p.ground);
        g_showing = false;
        if (!h) return;
        Hole& e = g_holes[p.id];
        e.ref.Set(h);
        e.p = p;
        if (++g_holesShown <= 4) UE_LOGI("dig_sync: CLIENT the host's hole %u shown at (%.0f,%.0f,%.0f)", p.id, p.x, p.y, p.z);
        return;
    }
    if (!IsHost() || senderSlot <= 0 || senderSlot >= static_cast<int>(N::kMaxPeers) || p.op != 1) return;
    auto it = g_holes.find(p.id);
    void* const h = it == g_holes.end() ? nullptr : it->second.ref.Get();
    void* const body = Body(senderSlot);
    ue_wrap::FVector by{}, at{};
    const bool reach = h && body && E::TryGetActorLocation(body, by) && E::TryGetActorLocation(h, at) &&
                       (at.X - by.X) * (at.X - by.X) + (at.Y - by.Y) * (at.Y - by.Y) + (at.Z - by.Z) * (at.Z - by.Z) <=
                           kFillReachCm * kFillReachCm;
    if (!reach) {
        // Refused: the client's copy comes back. Already gone: the host's going answered.
        if (h) g_session->SendReliableToSlot(senderSlot, N::ReliableKind::DigHole, &it->second.p, sizeof(it->second.p));
        if (++g_refused <= 4) UE_LOGW("dig_sync: HOST slot %d's fill of hole %u refused", senderSlot, p.id);
        return;
    }
    UE_LOGI("dig_sync: HOST slot %d filled hole %u", senderSlot, p.id);
    E::DestroyActor(h);   // its going is named to every client on the next tick
}

void OnDisconnect() {
    if (g_refusedTimers || g_extraRuns || g_asked || g_dug || g_refused || g_revealsRefused || g_holesSent ||
        g_holesShown)
        UE_LOGI("dig_sync: session end -- spawner runs refused %u, runs around clients %u; digs asked %u, dug for "
                "clients %u, refused %u; reveals refused %u; holes named %u, shown %u, gone %u, filled %u, touches "
                "refused %u", g_refusedTimers, g_extraRuns, g_asked, g_dug, g_refused, g_revealsRefused, g_holesSent,
                g_holesShown, g_holesGone, g_fills, g_touchesRefused);
    g_refusedTimers = g_extraRuns = g_asked = g_dug = g_refused = g_revealsRefused = 0;
    g_holesSent = g_holesShown = g_holesGone = g_fills = g_touchesRefused = 0;
    g_digs.clear();
    g_newHoles.clear();
    if (IsClient())
        for (auto& e : g_holes)
            if (void* const h = e.second.ref.Get()) E::DestroyActor(h);
    g_holes.clear();
    for (bool& b : g_ready) b = false;
    g_inDig = 0;
    for (uint64_t& t : g_lastAt) t = 0;
}

}  // namespace coop::dig_sync
