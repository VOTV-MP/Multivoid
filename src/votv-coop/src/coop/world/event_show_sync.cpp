// coop/world/event_show_sync.cpp -- see coop/world/event_show_sync.h.
//
// 0.9.0n. event_fossilBoarWar_C's graph: the first delay's resume (entry 69) spawns the hounds and boars, then plays
// PlaySound2D(piramid_step_far-01, volume 10, pitch 0), PlaySound2D(chamberAppear, 1, 0.5) and
// PlayWorldCameraShake(piramidPingShake_C at camera 0, 10000 inner and outer, falloff 1). hillRollerSpawner_C: its box
// runs Spawn, which makes the rolling props (the prop lane carries them), and then its `Audio` component is activated.
// alienJump_C: its box shows it and sets canJump; its 0.1 s timer runs spawn (which throws the props, each with
// SpawnSoundAttached(outsideAlien-08, volume 3, att_default)) once the player is in sight, then hides it.
// arirShipAppear_C: placed in the level; its box runs appear(true), which fades it in, lights its radar point and counts
// an active event; its own tick runs appear(false) for a player who has looked at it, or by daylight.

#include "coop/world/event_show_sync.h"

#include "coop/creatures/served_player.h"
#include "coop/element/bind_wait.h"        // Hold: a cue whose cutout's class is still loading here
#include "coop/element/mirror_managers.h"  // WaMirrors
#include "coop/element/registry.h"
#include "coop/element/world_actor.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/world/world_actor_sync.h"
#include "ue_wrap/actors/alien_jump.h"
#include "ue_wrap/actors/arir_ship.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/camera_shake.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace coop::event_show_sync {
namespace {

namespace AJ = ue_wrap::alien_jump;
namespace AS = ue_wrap::arir_ship;
namespace N  = coop::net;
namespace E  = ue_wrap::engine;
namespace R  = ue_wrap::reflection;
namespace SP = coop::served_player;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowBoarWar, "event_show_sync", L"event_fossilBoarWar_C", L"ExecuteUbergraph_event_fossilBoarWar", Declared);
UE_FACT_FN(kRowHillRoller, "event_show_sync", L"hillRollerSpawner_C", L"Spawn", Declared);
UE_FACT_FN(kRowWalkerBegin, "event_show_sync", L"fakeRadarWalker_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowAlienBegin, "event_show_sync", L"alienJump_C", L"ReceiveBeginPlay", Declared);
UE_FACT_FN(kRowAlienBox, "event_show_sync", L"alienJump_C",
           L"BndEvt__hillRollerSpawner_Box_K2Node_ComponentBoundEvent_1_ComponentBeginOverlapSignature__DelegateSignature",
           Declared);
UE_FACT_FN(kRowAlienSpawn, "event_show_sync", L"alienJump_C", L"spawn", Declared);
UE_FACT_FN(kRowShipAppear, "event_show_sync", L"arirShipAppear_C", L"appear", Declared);

constexpr int32_t kBoarResume = 69;   // the first Delay's resume in the boar war's graph
constexpr float kBoarShakeRadius = 10000.f;
constexpr int kTagBase = 0x45530000;  // 'ES', then the row
constexpr int kTagWalkerBegin = 0x45530101;
constexpr int kTagAlienBegin = 0x45530102;
// The standing actors the world-actor lane carries: the events' own, the Halloween pumpkins, which the host's level load
// bears before its session, and a saved game's ominous bunny (coop/world/easter_sync).
constexpr const wchar_t* kStanding[] = {L"saltpile_C", L"fakeRadarWalker_C", L"alienJump_C", L"halloweenPumpkin_C",
                                        L"ominousBunny_C"};

std::atomic<N::Session*> g_session{nullptr};
bool g_watchTried = false;
sg::EntryReader g_entry;   // of the one graph a row names an entry of
Counts g_counts;
bool g_walked = false;     // HOST: the standing actors of the world below were enrolled
uint32_t g_walkedGen = 0;
bool g_walkHeld = false;   // [dev] a drill's hold on that walk
std::vector<ue_wrap::CachedObjRef> g_thrown;  // CLIENT: the copies that threw: none is shown again

N::Session* Running(N::Role role) {
    N::Session* const s = g_session.load(std::memory_order_acquire);
    return s && s->running() && s->role() == role ? s : nullptr;
}

bool InMap(const N::EventCuePayload& p) {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z) && std::fabs(p.x) <= N::kMaxCoord &&
           std::fabs(p.y) <= N::kMaxCoord && std::fabs(p.z) <= N::kMaxCoord;
}

// A sound by its object path, loaded when this world has not asked for it yet.
void* Sound(const wchar_t* path) {
    void* const s = E::FindSound(std::wstring(L"SoundWave ") + path);
    return s ? s : ue_wrap::asset_load::LoadObjectByPath(path);
}

// ---- The host's payloads

bool FillNothing(const sg::Call&, N::EventCuePayload&) { return true; }

bool FillPlace(const sg::Call& c, N::EventCuePayload& p) {
    ue_wrap::FVector at{};
    if (!E::TryGetActorLocation(c.object, at)) return false;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    return true;
}

// A world actor crosses by its element id, which a birth still queued gets here, its spawn sent ahead of the cue.
bool FillElement(void* actor, N::EventCuePayload& p) {
    const unsigned int eid = coop::world_actor_sync::HostEnroll(actor);
    if (!eid) return false;
    p.x = static_cast<float>(eid);
    return true;
}

bool FillAlienUp(const sg::Call& c, N::EventCuePayload& p) {
    bool canJump = false;
    return AJ::ReadCanJump(c.object, canJump) && canJump && FillElement(c.object, p);
}

bool FillAlienGone(const sg::Call& c, N::EventCuePayload& p) { return FillElement(c.object, p); }

// The ship's `appear` runs for its coming and its going; only the coming is sent.
bool FillShipUp(const sg::Call& c, N::EventCuePayload&) {
    bool visible = false;
    return AS::ReadVisible(c.object, visible) && visible;
}

// ---- What the guest plays: the jumping alien

// The element id a cutout's cue names: a whole one in the host's range before it is cast, else 0.
uint32_t AlienEid(const N::EventCuePayload& p) {
    if (!std::isfinite(p.x) || p.x != std::floor(p.x) || p.x < 1.f ||
        p.x >= static_cast<float>(coop::element::kHostRangeSize))
        return 0;
    return static_cast<uint32_t>(p.x);
}

// This guest's copy of the cutout a cue names.
void* AlienCopy(const N::EventCuePayload& p) {
    const uint32_t eid = AlienEid(p);
    if (!eid) return nullptr;
    coop::element::WorldActor* const el =
        coop::element::WaMirrors().Get(static_cast<coop::element::ElementId>(eid));
    void* const actor = el ? el->GetActor() : nullptr;
    return actor && el->HoldsLive(actor) && AJ::IsClass(actor) ? actor : nullptr;
}

bool Thrown(void* copy) {
    for (const ue_wrap::CachedObjRef& ref : g_thrown)
        if (ref.Get() == copy) return true;
    return false;
}

bool PlayAlienUp(const N::EventCuePayload& p) {
    void* const copy = AlienCopy(p);
    bool hidden = false;
    if (!copy || !AJ::ReadHidden(copy, hidden)) return false;
    if (!hidden || Thrown(copy)) return true;
    if (!AJ::ShowWithCry(copy)) return false;
    ++g_counts.alienUps;
    UE_LOGI("event_show: CLIENT the jumping alien (eid %.0f) stands up", p.x);
    return true;
}

// The host's cutout plays this once on each prop it throws; a guest hears one, where the cutout stands.
bool PlayAlienGone(const N::EventCuePayload& p) {
    void* const copy = AlienCopy(p);
    void* const local = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!copy || !local || !E::TryGetActorLocation(copy, at)) return false;
    void* const sound = Sound(L"/Game/audio/effects/outsideAlien-08.outsideAlien-08");
    void* const falloff = ue_wrap::asset_load::LoadObjectByPath(L"/Game/audio/misc/att_default.att_default");
    const bool played = sound && falloff;
    if (played) E::PlaySoundAtLocation(local, sound, at, falloff, 3.f, 1.f);
    const bool hid = AJ::Hide(copy);
    ue_wrap::CachedObjRef ref;
    ref.Set(copy);
    g_thrown.push_back(ref);
    if (played && hid) ++g_counts.alienGones;
    UE_LOGI("event_show: CLIENT the jumping alien (eid %.0f) has thrown (sound %d, hidden %d)", p.x, played ? 1 : 0,
            hid ? 1 : 0);
    return played && hid;
}

// ---- What the guest plays: the Ariral ship

// The guest's own level ship runs the game's own appear, unless it is up already. The end of its fade would add the
// sixteen mails that the host's end already sends to every inbox, so spawn_authority refuses it here.
bool PlayShipUp(const N::EventCuePayload&) {
    void* const ship = AS::Find();
    bool visible = false;
    if (!AS::ReadVisible(ship, visible)) return false;
    if (visible) return true;
    if (!AS::Appear(ship)) return false;
    ++g_counts.shipUps;
    UE_LOGI("event_show: CLIENT the Ariral ship appears");
    return true;
}

// ---- What the guest plays: the rumbles

// The game shakes at its own camera 0 wherever that player stands, so the guest shakes at its own.
bool PlayBoarWar(const N::EventCuePayload&) {
    void* const local = coop::players::Registry::Get().Local();
    if (!local) return false;
    void* const step = Sound(L"/Game/audio/effects/piramid_step_far-01.piramid_step_far-01");
    void* const appear = Sound(L"/Game/audio/effects/chamberAppear.chamberAppear");
    void* shake = ue_wrap::object_index::ClassByName(L"piramidPingShake_C");
    if (!shake) shake = ue_wrap::asset_load::LoadObjectByPath(L"/Game/meshes/piramid/piramidPingShake.piramidPingShake_C");
    if (step) { E::PlaySound2D(local, step, 10.f, 0.f, 0.f, true); ++g_counts.boarSounds; }
    if (appear) { E::PlaySound2D(local, appear, 1.f, 0.5f, 0.f, true); ++g_counts.boarSounds; }
    const bool shook = shake && E::PlayWorldCameraShake(local, shake, E::GetCameraLocation(), kBoarShakeRadius,
                                                        kBoarShakeRadius, 1.f);
    if (shook) ++g_counts.boarShakes;
    UE_LOGI("event_show: CLIENT the boar war's rumble (sounds %d %d, shake %d)", step ? 1 : 0, appear ? 1 : 0,
            shook ? 1 : 0);
    return step && appear && shook;
}

bool PlayHillRoller(const N::EventCuePayload& p) {
    void* const local = coop::players::Registry::Get().Local();
    E::ClassAudio audio;
    if (!InMap(p) || !local || !E::ReadClassAudio(L"hillRollerSpawner_C", L"Audio_GEN_VARIABLE", audio)) return false;
    E::PlaySoundAtLocation(local, audio.sound, {p.x, p.y, p.z}, audio.falloff, audio.volume, audio.pitch);
    ++g_counts.rollers;
    UE_LOGI("event_show: CLIENT the hill roller's rumble at (%.0f, %.0f, %.0f), vol %.2f pitch %.2f", p.x, p.y, p.z,
            audio.volume, audio.pitch);
    return true;
}

// ---- The table

struct Row {
    uint32_t cue;
    const ue_wrap::facts::Function* fn;
    int32_t entry;  // a graph's EntryPoint, or -1 for any call
    bool after;     // watched after the body, else before it
    bool (*fill)(const sg::Call&, N::EventCuePayload&);  // HOST: the payload; false sends nothing
    bool (*play)(const N::EventCuePayload&);             // CLIENT: false when it was not played whole
};
constexpr Row kRows[] = {
    {kCueBoarWar, &kRowBoarWar, kBoarResume, false, &FillNothing, &PlayBoarWar},
    {kCueHillRoller, &kRowHillRoller, -1, true, &FillPlace, &PlayHillRoller},
    {kCueAlienUp, &kRowAlienBox, -1, true, &FillAlienUp, &PlayAlienUp},
    {kCueAlienGone, &kRowAlienSpawn, -1, true, &FillAlienGone, &PlayAlienGone},
    {kCueShipUp, &kRowShipAppear, -1, true, &FillShipUp, &PlayShipUp},
};
constexpr int kRowCount = static_cast<int>(std::size(kRows));
bool g_held[kRowCount] = {};   // [dev] a drill's hold on a row's send
uint32_t g_fired[kRowCount] = {};  // [dev] the host's seam of each row, held or not

// HOST: one row's payload, to every client, or to the one `slot`.
void Send(N::Session& s, const N::EventCuePayload& p, int slot) {
    const bool ok = slot < 0 ? s.SendReliable(N::ReliableKind::EventCue, &p, sizeof(p))
                             : s.SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    UE_LOGI("event_show: HOST cue %u (%.0f, %.0f, %.0f) slot %d sent=%d", p.cueId, p.x, p.y, p.z, slot, ok ? 1 : 0);
}

bool NamesCopy(const N::EventCuePayload& p) { return p.cueId == kCueAlienUp || p.cueId == kCueAlienGone; }

void PlayHere(const N::EventCuePayload& p);

void ReplayCue(const uint8_t* bytes, size_t n, int) {
    N::EventCuePayload p{};
    if (n != sizeof(p)) return;
    std::memcpy(&p, bytes, sizeof(p));
    PlayHere(p);
}

// CLIENT: a cutout's spawn can wait here for its class to load while the cue behind it does not, so the cue waits for
// the copy, in the order the host sent them.
bool WaitsForCopy(const N::EventCuePayload& p) {
    if (!NamesCopy(p)) return false;
    const uint32_t eid = AlienEid(p);
    return eid && coop::element::bind_wait::Hold(eid, static_cast<uint16_t>(N::ReliableKind::EventCue), /*senderSlot=*/0,
                                                 &ReplayCue, &p, sizeof(p), /*coalesce=*/false);
}

void PlayHere(const N::EventCuePayload& p) {
    if (!Running(N::Role::Client) || WaitsForCopy(p)) return;
    for (const Row& r : kRows)
        if (r.cue == p.cueId && !r.play(p)) UE_LOGW("event_show: CLIENT cue %u was not played", p.cueId);
}

bool Held(uint32_t cue) {
    for (int i = 0; i < kRowCount; ++i)
        if (kRows[i].cue == cue) return g_held[i];
    return false;
}

void HostFire(const sg::Call& c) {
    const int i = c.tag - kTagBase;
    N::Session* const s = Running(N::Role::Host);
    if (i < 0 || i >= kRowCount || !s || !s->connected() || !c.object) return;
    const Row& r = kRows[i];
    if (r.entry >= 0 && g_entry.Of(c) != r.entry) return;
    ++g_fired[i];
    N::EventCuePayload p{};
    p.cueId = r.cue;
    if (!g_held[i] && r.fill(c, p)) Send(*s, p, -1);
}

sg::Verdict OnRowPre(const sg::Call& c) {
    HostFire(c);
    return sg::Verdict::Run;
}

// ---- The actors that read "the player"

// HOST: from now on `actor`'s camera reads answer the player nearest `anchor`.
void Serve(void* actor, const ue_wrap::FVector& anchor) {
    if (SP::ServedSlot(actor) == SP::kNearestSlot) return;
    if (!SP::ServeNearest(actor, anchor, SP::kPlayerCamera))
        UE_LOGW("event_show: %p could not be served (its seam is not ready); it reads the host", actor);
}

// A walker jumps about its birth point, 20 m at most, so where it stands now is near enough to measure from.
void ServeWalker(void*, void* walker) {
    ue_wrap::FVector at{};
    if (R::IsLive(walker) && E::TryGetActorLocation(walker, at)) Serve(walker, at);
}

void OnWalkerBeginPost(const sg::Call& c) {
    if (Running(N::Role::Host) && c.object) ServeWalker(nullptr, c.object);
}

// The cutout's sight is measured for the player nearest its trigger box, the one who sprang it.
void ServeAlien(void* actor) {
    ue_wrap::FVector box{};
    if (R::IsLive(actor) && AJ::TriggerPlace(actor, box)) Serve(actor, box);
}

void OnAlienBeginPost(const sg::Call& c) {
    if (Running(N::Role::Host) && c.object) ServeAlien(c.object);
}

// A joiner's world: each standing cutout is served, and one that is up is told, after its spawn.
void JoinAlien(void* slot, void* actor) {
    ServeAlien(actor);
    N::Session* const s = Running(N::Role::Host);
    bool canJump = false, hidden = true;
    if (!s || Held(kCueAlienUp) || !AJ::ReadCanJump(actor, canJump) || !canJump || !AJ::ReadHidden(actor, hidden) ||
        hidden)
        return;
    N::EventCuePayload p{};
    p.cueId = kCueAlienUp;
    if (FillElement(actor, p)) Send(*s, p, *static_cast<const int*>(slot));
}

// A joiner's world: the Ariral ship that is up is told to it.
void JoinShip(int slot) {
    N::Session* const s = Running(N::Role::Host);
    bool visible = false;
    if (!s || Held(kCueShipUp) || !AS::ReadVisible(AS::Find(), visible) || !visible) return;
    N::EventCuePayload p{};
    p.cueId = kCueShipUp;
    Send(*s, p, slot);
}

void Enrol(void* count, void* actor) {
    if (coop::world_actor_sync::HostEnroll(actor)) ++*static_cast<int*>(count);
}

}  // namespace

void Install(N::Session* session) {
    g_session.store(session, std::memory_order_release);
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once for each row.
    for (int i = 0; i < kRowCount; ++i) {
        const Row& r = kRows[i];
        const bool ok = sg::WatchName(*r.fn, kTagBase + i, r.after ? nullptr : &OnRowPre, r.after ? &HostFire : nullptr);
        if (!ok) UE_LOGE("event_show: the watch on %ls::%ls was refused", r.fn->Class(), r.fn->Name());
    }
    if (!sg::WatchName(kRowWalkerBegin, kTagWalkerBegin, nullptr, &OnWalkerBeginPost))
        UE_LOGE("event_show: the watch on the radar walker's begin play was refused");
    if (!sg::WatchName(kRowAlienBegin, kTagAlienBegin, nullptr, &OnAlienBeginPost))
        UE_LOGE("event_show: the watch on the jumping alien's begin play was refused");
}

void Tick() {
    if (!Running(N::Role::Host) || !coop::world_actor_sync::IsInstalled() || !coop::host_world_settle::Settled()) return;
    ue_wrap::world_identity::CurrentWorld();  // a change of world is observed on a read
    const uint32_t gen = ue_wrap::world_identity::Generation();
    if (g_walkHeld || (g_walked && g_walkedGen == gen)) return;
    g_walked = true;
    g_walkedGen = gen;
    int enrolled = 0;
    for (const wchar_t* cls : kStanding) ue_wrap::world_instances::ForEach(cls, &Enrol, &enrolled);
    if (enrolled) UE_LOGI("event_show: HOST %d standing event actors enrolled", enrolled);
}

void OnPeerWorldReady(int slot) {
    if (!Running(N::Role::Host)) return;
    const int walkers = ue_wrap::world_instances::ForEach(L"fakeRadarWalker_C", &ServeWalker, nullptr);
    const int aliens = ue_wrap::world_instances::ForEach(L"alienJump_C", &JoinAlien, &slot);
    if (walkers || aliens)
        UE_LOGI("event_show: slot %d's world is ready -- standing walkers %d, jumping aliens %d", slot, walkers, aliens);
    JoinShip(slot);
}

// The flyby's own montage and timelines move its parts and end it; its tick drives the scan cone.
void OnMirrorMaterialized(void* actor) {
    if (!actor || !R::IsLive(actor) || !R::NameEquals(R::NameOf(R::ClassOf(actor)), L"arirShip_C")) return;
    E::SetActorTickEnabled(actor, true);
    UE_LOGI("event_show: CLIENT the Ariral flyby plays itself -- its tick is on");
}

bool OnCue(const N::EventCuePayload& p) {
    for (const Row& r : kRows) {
        if (r.cue != p.cueId) continue;
        // A world actor's spawn is applied from the posted queue, so the cue that names its copy goes there behind it.
        if (NamesCopy(p)) ue_wrap::game_thread::Post([p] { PlayHere(p); });
        else PlayHere(p);
        return true;
    }
    return false;
}

void OnDisconnect() {
    g_counts = {};
    g_walked = false;
    g_walkHeld = false;
    g_thrown.clear();
    for (bool& held : g_held) held = false;
}

bool DevHoldWalk(bool held) {
    if (held && g_walked) return false;
    g_walkHeld = held;
    return true;
}

void DevHold(uint32_t cue, bool held) {
    for (int i = 0; i < kRowCount; ++i)
        if (kRows[i].cue == cue) g_held[i] = held;
}

uint32_t DevFired(uint32_t cue) {
    for (int i = 0; i < kRowCount; ++i)
        if (kRows[i].cue == cue) return g_fired[i];
    return 0;
}

Counts GetCounts() { return g_counts; }

}  // namespace coop::event_show_sync
