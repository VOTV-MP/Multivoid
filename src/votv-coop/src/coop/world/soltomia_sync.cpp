// coop/world/soltomia_sync.cpp -- see coop/world/soltomia_sync.h.
//
// soltomiaCleaning_C (0.9.0n): its begin play sets its event, finds the ATV and the door keys and clears the ATV's dirt.
// Its box's begin overlap, once, unhides it, plays the ATV's damage sound and its dust, turns the ATV's physics off and
// teleports it to the Soltomia, shuts the garage door, unjams three doors, sets `active`, drops the door's locks and
// talks. `opened`, while `active`, plays its montage after 0.5 s: the notify `throw` hides its mesh, spawns
// prop_sponge_solto_C with a push, turns the ATV's physics on and stops its squeak and dust; the montage's end destroys
// it, and its end cancels the jams and clears its event.

#include "coop/world/soltomia_sync.h"

#include "world_actor_detail.h"  // the world-actor lane's one-spawn pass for a client

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/core/ufunction_hook.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_anim.h"
#include "ue_wrap/facts/function_row.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace coop::soltomia_sync {
namespace {

namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

constexpr const wchar_t* kClass = L"soltomiaCleaning_C";
UE_FACT_FN(kRowBeginPlay, "soltomia_sync", L"soltomiaCleaning_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowBox, "soltomia_sync", L"soltomiaCleaning_C",
           L"BndEvt__soltomiaCleaning_Box_K2Node_ComponentBoundEvent_0_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowOpened, "soltomia_sync", L"soltomiaCleaning_C", L"opened", Declared);
UE_FACT_FN(kRowDestroyed, "soltomia_sync", L"soltomiaCleaning_C", L"ReceiveDestroyed", Declared);
UE_FACT_FN(kRowBeginDeferredSpawn, "soltomia_sync", L"GameplayStatics", L"BeginDeferredActorSpawnFromClass", Declared);
constexpr int kTagBegin = 0x534F4C42;    // 'SOLB'
constexpr int kTagBox = 0x534F4C58;      // 'SOLX'
constexpr int kTagOpened = 0x534F4C4F;   // 'SOLO'
constexpr int kTagEnd = 0x534F4C45;      // 'SOLE'

std::atomic<N::Session*> g_session{nullptr};
bool g_watchesTried = false, g_hooked = false;
ue_wrap::CachedObjRef g_copy;         // CLIENT: the copy this lane spawned
float g_yaw = 0.f;                    // CLIENT: the host's Soltomia's yaw, which its cue 111 brings before its place
ue_wrap::CachedObjRef g_shown;        // HOST: the Soltomia whose show was sent: the one this lane mirrors
bool g_secondSaid = false;            // HOST: a second active Soltomia was named in the log
int g_lastJoinRow = 0;                // HOST: the row (1-4) the last joiner's answer chose; 0 none
bool g_copyStill = false;             // CLIENT [dev]: the copy never plays its montage, so only cue 131 can end it
uint32_t g_showsIgnored = 0;          // CLIENT: shows dropped for a live copy
uint32_t g_boxPosts = 0;              // HOST: box runs seen while active, before the once-per-Soltomia dedupe
uint32_t g_birthsEnded = 0;           // CLIENT: props the copy's throws made, ended
std::vector<ue_wrap::CachedObjRef> g_born;  // CLIENT: what the copy's throw made, ended next tick (game thread only)

bool IsClient() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->role() == N::Role::Client;
}

int ReadBool(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return -1;
    return (static_cast<const uint8_t*>(obj)[off] & mask) != 0 ? 1 : 0;
}

void WriteBool(void* obj, const wchar_t* name, bool v) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask) || off < 0) return;
    uint8_t& b = static_cast<uint8_t*>(obj)[off];
    b = v ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
}

void* Field(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return nullptr;
    void* v = nullptr;
    std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

// A function of `obj` (its own or an ancestor's) with no parameters.
bool Run(void* obj, const wchar_t* fnName) {
    void* const fn = obj ? R::FindDispatchFunction(R::ClassOf(obj), fnName, nullptr) : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    return ue_wrap::Call(obj, f);
}

void Send(uint32_t cue, float x, float y, float z) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->connected() || s->role() != N::Role::Host) return;
    N::EventCuePayload p{};
    p.cueId = cue;
    p.x = x;
    p.y = y;
    p.z = z;
    s->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p));
}

// The dev red arms, read once: the host's show and opened are not sent / a joiner is sent nothing.
bool SendOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::soltomia_send_off);
    return off;
}
bool JoinOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::soltomia_join_off);
    return off;
}
bool EndOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::soltomia_end_off);
    return off;
}

// HOST: the Soltomia a joiner is answered from, read fresh from the live actors: the one the live path mirrors while it is
// active, else the first active one, and the first live one for a Soltomia spawned and not yet shown.
struct Scan {
    void* shown = nullptr;
    void* firstActive = nullptr;
    void* firstLive = nullptr;
};
void ScanOne(void* ctx, void* obj, int32_t) {
    Scan* const s = static_cast<Scan*>(ctx);
    // ForEachInstance hands out the class default object too: never a Soltomia in the world (building_enrol's skip).
    if (!R::IsLive(obj) || R::NameStartsWith(R::NameOf(obj), L"Default__")) return;
    if (!s->firstLive) s->firstLive = obj;
    if (ReadBool(obj, L"active") != 1) return;
    if (!s->firstActive) s->firstActive = obj;
    if (g_shown.Is(obj)) s->shown = obj;
}
Scan ScanHost() {
    Scan s;
    if (void* const cls = ue_wrap::object_index::ClassByName(kClass)) ue_wrap::object_index::ForEachInstance(cls, &ScanOne, &s);
    return s;
}
void* ChosenOf(const Scan& s) { return s.shown ? s.shown : s.firstActive; }

// CLIENT: the copy's own begin play, box and end: the ATV, the doors and the event are the host's.
sg::Verdict OnClientRefusePre(const sg::Call& call) {
    if ((call.tag != kTagBegin && call.tag != kTagBox && call.tag != kTagEnd) || !IsClient())
        return sg::Verdict::Run;
    return sg::Verdict::Cancel;
}

// HOST: its box ran. Its POST runs on every overlap (the BP's DoOnce sits inside the handler), so a shown Soltomia is
// sent once, yaw first. The cue carries no id: the lane mirrors the first active Soltomia and names a second.
void OnBoxPost(const sg::Call& call) {
    if (call.tag != kTagBox || IsClient() || !call.object || ReadBool(call.object, L"active") != 1) return;
    ++g_boxPosts;
    if (SendOff()) return;
    if (g_shown.Is(call.object)) return;
    if (g_shown.Alive()) {
        if (!g_secondSaid) UE_LOGW("soltomia: a second Soltomia is active -- this lane mirrors one");
        g_secondSaid = true;
        return;
    }
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!ue_wrap::engine::TryGetActorLocation(call.object, at)) return;
    ue_wrap::engine::TryGetActorRotation(call.object, rot);
    g_shown.Set(call.object);
    Send(kCueSoltomiaYaw, rot.Yaw, 0.f, 0.f);
    Send(kCueSoltomiaShow, at.X, at.Y, at.Z);
    UE_LOGI("soltomia: the host's Soltomia shows at (%.0f,%.0f,%.0f) yaw %.0f -- sent", at.X, at.Y, at.Z, rot.Yaw);
}

// HOST: the garage door opened. The BP restarts its montage on every `opened` while active and the door fires its delegate
// once per opening, so each one is sent, the mirrored Soltomia's only.
void OnOpenedPost(const sg::Call& call) {
    if (call.tag != kTagOpened || IsClient() || !call.object || !g_shown.Is(call.object) ||
        ReadBool(call.object, L"active") != 1 || SendOff())
        return;
    Send(kCueSoltomiaOpened, 0.f, 0.f, 0.f);
    UE_LOGI("soltomia: the host's Soltomia is opened on -- sent");
}

// HOST: the mirrored Soltomia ended (its montage's end destroys it): the copy is ended with it, so a copy whose own
// montage failed or was cut short does not live to the world's end. Matched by identity, since the actor is going.
void OnEndPost(const sg::Call& call) {
    if (call.tag != kTagEnd || IsClient() || !call.object || g_shown.Raw() != call.object) return;
    g_shown.Reset();
    if (EndOff()) {
        UE_LOGI("soltomia: the host's Soltomia ended -- soltomia_end_off, not sent");
        return;
    }
    Send(kCueSoltomiaEnd, 0.f, 0.f, 0.f);
    UE_LOGI("soltomia: the host's Soltomia ended -- sent");
}

// The post hook of a BP deferred spawn runs inside ProcessEvent, on the game thread as Tick does: no lock.
void OnBeginDeferred(void* /*context*/, void* srcObj, void* spawned) {
    if (!spawned || !g_copy.Is(srcObj)) return;
    g_born.emplace_back();
    g_born.back().Set(spawned);
}

void EndBorn() {
    if (g_born.empty()) return;
    std::vector<ue_wrap::CachedObjRef> born;
    born.swap(g_born);
    int ended = 0;
    for (const ue_wrap::CachedObjRef& o : born)
        if (void* const p = o.Get(); p && ue_wrap::engine::DestroyActor(p)) ++ended;
    if (ended) {
        g_birthsEnded += static_cast<uint32_t>(ended);
        UE_LOGI("soltomia: %d prop(s) this copy's throw made ended -- the host's cross", ended);
    }
}

void Show(const N::EventCuePayload& p) {
    // The host's place and yaw are a peer's words: a non-finite one never reaches a spawn.
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z) || !std::isfinite(g_yaw)) {
        UE_LOGW("soltomia: a show with a non-finite place or yaw -- dropped");
        return;
    }
    if (g_copy.Alive()) {
        ++g_showsIgnored;
        UE_LOGI("soltomia: a second show for a live copy -- ignored");
        return;
    }
    void* cls = ue_wrap::object_index::ClassByName(kClass);
    if (!cls) cls = R::FindClass(kClass);
    // Never spawned in this world, its class is not loaded yet: the game's own load of it.
    if (!cls) cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/soltomiaCleaning.soltomiaCleaning_C");
    const ue_wrap::FVector at{p.x, p.y, p.z};
    const ue_wrap::FRotator rot{0.f, g_yaw, 0.f};
    // Its class is on the world-actor lane's list, which refuses a client's own spawn of it: this one is let through.
    if (cls) coop::world_actor_sync::detail::SetIncomingClass(cls);
    void* const copy = cls ? ue_wrap::engine::BeginDeferredSpawn(cls, at, rot) : nullptr;
    coop::world_actor_sync::detail::ClearIncomingClass();
    if (!copy) {
        UE_LOGW("soltomia: the host's Soltomia shows, and this world could not make a copy (class %s)", cls ? "found" : "not found");
        return;
    }
    // Known before its begin play runs, which the gate refuses for it.
    g_copy.Set(copy);
    ue_wrap::engine::FinishDeferredSpawn(copy, at, rot);
    if (!g_copy.Alive()) {
        g_copy.Reset();
        return;
    }
    // As its box's run shows it: its squeak, itself, its dust, `active` and its talk.
    ue_wrap::component_calls::Activate(Field(copy, L"squeak"), false);
    ue_wrap::engine::SetActorHiddenInGame(copy, false);
    ue_wrap::component_calls::Activate(Field(copy, L"ParticleSystem"), true);
    WriteBool(copy, L"active", true);
    Run(copy, L"talking");
    UE_LOGI("soltomia: the host's Soltomia shows here too, at (%.0f,%.0f,%.0f) yaw %.0f (copy %p)", p.x, p.y, p.z, g_yaw,
            copy);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchesTried) return;
    g_watchesTried = true;
    // A refusal is final for this game build: one attempt each, the outcome said once.
    if (sg::WatchName(kRowBeginPlay, kTagBegin, &OnClientRefusePre, nullptr))
        UE_LOGI("soltomia: its begin play is watched");
    else
        UE_LOGE("soltomia_sync: the watch on %ls::%ls was refused", (kRowBeginPlay).Class(), (kRowBeginPlay).Name());
    if (sg::WatchName(kRowBox, kTagBox, &OnClientRefusePre, &OnBoxPost))
        UE_LOGI("soltomia: its box is watched");
    else
        UE_LOGE("soltomia_sync: the watch on %ls::%ls was refused", (kRowBox).Class(), (kRowBox).Name());
    if (sg::WatchName(kRowOpened, kTagOpened, nullptr, &OnOpenedPost))
        UE_LOGI("soltomia: its opened is watched");
    else
        UE_LOGE("soltomia_sync: the watch on %ls::%ls was refused", (kRowOpened).Class(), (kRowOpened).Name());
    if (sg::WatchName(kRowDestroyed, kTagEnd, &OnClientRefusePre, &OnEndPost))
        UE_LOGI("soltomia: its end is watched");
    else
        UE_LOGE("soltomia_sync: the watch on %ls::%ls was refused", (kRowDestroyed).Class(), (kRowDestroyed).Name());
}

void Tick() {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running()) return;
    if (!g_hooked && s->role() == N::Role::Client &&
        (g_hooked = ue_wrap::ufunction_hook::InstallPostHook(ue_wrap::facts::Resolve(kRowBeginDeferredSpawn),
                                                             &OnBeginDeferred)))
        UE_LOGI("soltomia: a client's copy's births are caught");
    EndBorn();
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId != kCueSoltomiaShow && p.cueId != kCueSoltomiaYaw && p.cueId != kCueSoltomiaOpened &&
        p.cueId != kCueSoltomiaEnd)
        return false;
    if (!IsClient()) return true;
    if (p.cueId == kCueSoltomiaYaw) {
        g_yaw = p.x;
    } else if (p.cueId == kCueSoltomiaShow) {
        Show(p);
    } else if (p.cueId == kCueSoltomiaEnd) {
        // The copy's own montage may have ended it first, and then there is nothing to end.
        void* const copy = g_copy.Get();
        const bool ended = copy && ue_wrap::engine::DestroyActor(copy);
        g_copy.Reset();
        UE_LOGI("soltomia: the host's Soltomia ended, and this copy is ended (%s)", ended ? "was live" : "had ended");
    } else {
        void* const copy = g_copy.Get();
        const bool ran = copy && !g_copyStill && Run(copy, L"opened");
        UE_LOGI("soltomia: the host's Soltomia is opened on, and this copy plays it (ran=%d%s)", ran ? 1 : 0,
                g_copyStill ? ", held still by the dev end arm" : "");
    }
    return true;
}

// MTA's join answer has this shape: CMapManager::SendMapInformation (CMapManager.cpp:195-225, called at the join, :548)
// reads each element's CURRENT state from the live list and sends an entity-add per element, not a replay of the events
// that made it. Divergence: its add and remove carry an ElementID, ours carry none (one Soltomia is mirrored).
//
// Read fresh at the call: a Soltomia shown before this lane's watches were live, or by a second fire, is answered as it
// stands, and then recorded as the one this lane mirrors, so its later opened (112) and end (131) cross to this joiner.
// The montage's 0.5 s lead (the door opened, the montage not yet made) reads as row 2: that joiner gets a still copy
// until 131. Row 4, the sponge thrown, sends nothing: the creature's last seconds are not shown to a joiner (the window
// between the throw and the destroy), and the host's sponge crosses on the prop lane.
void SendJoin(int slot) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s || s->role() != N::Role::Host) return;
    if (JoinOff()) {
        UE_LOGI("soltomia: joiner slot %d -- soltomia_join_off, nothing sent", slot);
        return;
    }
    const Scan scan = ScanHost();
    void* const actor = ChosenOf(scan);
    if (!actor) {
        g_lastJoinRow = 1;
        UE_LOGI("soltomia: joiner slot %d -- row 1 (%s), sent none", slot,
                scan.firstLive ? "spawned, not yet shown" : "no live Soltomia");
        return;
    }
    if (!g_shown.Alive()) g_shown.Set(actor);
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!ue_wrap::engine::TryGetActorLocation(actor, at)) {
        UE_LOGW("soltomia: joiner slot %d -- the active Soltomia's place is unread, sent none", slot);
        return;
    }
    ue_wrap::engine::TryGetActorRotation(actor, rot);
    const bool montage = ue_wrap::anim::IsAnyMontagePlaying(Field(actor, L"solt"));
    const bool sponge = ue_wrap::engine::IsComponentVisible(Field(actor, L"StaticMesh"));
    const int row = !montage ? 2 : sponge ? 3 : 4;
    g_lastJoinRow = row;
    const char* const state = row == 2 ? "shown, no montage playing"
                              : row == 3 ? "montage playing, sponge held" : "montage playing, sponge thrown or unread";
    char sent[24] = "";
    auto send = [&](uint32_t cue, float x, float y, float z) {
        N::EventCuePayload p{};
        p.cueId = cue;
        p.x = x;
        p.y = y;
        p.z = z;
        if (!s->SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p))) {
            UE_LOGW("soltomia: joiner slot %d -- cue %u was not queued", slot, cue);
            return;
        }
        std::snprintf(sent + std::strlen(sent), sizeof(sent) - std::strlen(sent), "%s%u", sent[0] ? "," : "", cue);
    };
    if (row != 4) {
        send(kCueSoltomiaYaw, rot.Yaw, 0.f, 0.f);
        send(kCueSoltomiaShow, at.X, at.Y, at.Z);
    }
    if (row == 3) send(kCueSoltomiaOpened, 0.f, 0.f, 0.f);
    UE_LOGI("soltomia: joiner slot %d -- row %d (%s), sent %s", slot, row, state, sent[0] ? sent : "none");
}

void OnDisconnect() {
    // The copy is this lane's own spawned actor: it does not outlive the session into single player, where its talk would
    // run on and its destroyed event would no longer be refused. IsClient() still holds here, so that event is.
    if (void* const copy = g_copy.Get()) ue_wrap::engine::DestroyActor(copy);
    EndBorn();
    g_copy.Reset();
    g_shown.Reset();
    g_secondSaid = false;
    g_lastJoinRow = 0;
    g_copyStill = false;
    g_showsIgnored = 0;
    g_boxPosts = 0;
    g_birthsEnded = 0;
    g_session.store(nullptr, std::memory_order_release);
}

namespace dev {

void CopyState(bool& live, float& x, float& y, float& z, float& yaw, bool& montagePlaying) {
    live = montagePlaying = false;
    x = y = z = yaw = 0.f;
    void* const copy = g_copy.Get();
    ue_wrap::FVector at{};
    ue_wrap::FRotator rot{};
    if (!copy || !ue_wrap::engine::TryGetActorLocation(copy, at)) return;
    ue_wrap::engine::TryGetActorRotation(copy, rot);
    live = true;
    x = at.X;
    y = at.Y;
    z = at.Z;
    yaw = rot.Yaw;
    montagePlaying = ue_wrap::anim::IsAnyMontagePlaying(Field(copy, L"solt"));
}

uint32_t CopyBirthsEnded() { return g_birthsEnded; }

uint32_t ShowsIgnored() { return g_showsIgnored; }

uint32_t BoxPosts() { return g_boxPosts; }

int LastJoinRow() { return g_lastJoinRow; }

void HoldCopyStill() { g_copyStill = true; }

void HostState(bool& live, bool& active, bool& spongeVisible, bool& montagePlaying) {
    live = active = spongeVisible = montagePlaying = false;
    const Scan scan = ScanHost();
    void* const actor = ChosenOf(scan) ? ChosenOf(scan) : scan.firstLive;
    if (!actor) return;
    live = true;
    active = ReadBool(actor, L"active") == 1;
    spongeVisible = ue_wrap::engine::IsComponentVisible(Field(actor, L"StaticMesh"));
    montagePlaying = ue_wrap::anim::IsAnyMontagePlaying(Field(actor, L"solt"));
}

}  // namespace dev

}  // namespace coop::soltomia_sync
