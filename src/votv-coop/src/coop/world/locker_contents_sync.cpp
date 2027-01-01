// coop/world/locker_contents_sync.cpp -- see coop/world/locker_contents_sync.h.
//
// 0.9.0n. mainGamemode_C::ticker_lockerhead: RandomBoolWithWeight(0.08) -> a random locker_C's `head` := true; then
// RandomBoolWithWeight(0.01) -> lockerCorpse_C born at a random locker's transform. locker_C::open(true) with `head` bears a
// lockerguy_C (the scare, 2D) and clears it. lockerCorpse_C's parts are child actors, each machine's own; its begin play lets
// 26 loose remains fall and stains the floor. Neither is saved. A locker has no key and never moves: its place names it.

#include "coop/world/locker_contents_sync.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld
#include "coop/world/event_cue_sync.h"  // SendTo
#include "coop/world/sound_relay.h"     // RunForOther

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/devices/door_box.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace coop::locker_contents_sync {
namespace {

namespace DB = ue_wrap::door_box;
namespace N  = coop::net;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace WI = ue_wrap::world_instances;
namespace sg = ue_wrap::script_gate;
using ue_wrap::CachedObjRef;
using ue_wrap::FVector;

constexpr const wchar_t* kLockers[] = {L"locker_C", L"locker_personal_C", L"locker_death_C"};
constexpr const wchar_t* kCorpse = L"lockerCorpse_C";
constexpr const wchar_t* kScare = L"lockerguy_C";
UE_FACT_FN(kRowTickerLockerhead, "locker_contents_sync", L"mainGamemode_C", L"ticker_lockerhead", Declared);
UE_FACT_FN(kRowOpen, "locker_contents_sync", nullptr, L"open", AnyClass);  // the locker's, picked by the call's object
UE_FACT_FN(kRowCorpseBorn, "locker_contents_sync", L"lockerCorpse_C", L"ReceiveBeginPlay", Declared);
constexpr int kTagDice = 0x4C4B4852;       // 'LKHR'
constexpr int kTagOpen = 0x4C4B4F50;       // 'LKOP'
constexpr int kTagCorpse = 0x4C4B4350;     // 'LKCP'
constexpr float kSameCm = 10.f;            // a cue's locker stands within this of its place

N::Session* g_session = nullptr;
bool g_watchTried = false;
bool g_listed = false;       // CLIENT: the host's list for the announced world has started
bool g_saidNoHead = false;   // said once a session
std::vector<void*> g_headsBeforeDice;   // HOST: from the dice's start to its end, one call on the game thread
CachedObjRef g_opening;      // HOST: the locker whose opening began with a head in it
std::vector<CachedObjRef> g_corpsesBorn;  // HOST: those the begin-play watch saw; the object index holds one a tick late

bool Is(N::Role role) { return g_session && g_session->running() && g_session->role() == role; }

// A host with nobody to tell does nothing: the world it holds is read again at each join.
bool HostTells() { return Is(N::Role::Host) && g_session->connected(); }

// [dev] locker_drill=red: the host's words are dropped, as before the lane was written.
bool Struck() {
    static const bool s_red = coop::config::ResolveEnum(::coop::config_registry::rows::locker_drill) == "red";
    return s_red;
}

bool HeadBit(void* locker, uint8_t*& byte, uint8_t& mask) {
    static R::BoolOffset s_head{L"head"};
    int32_t off = 0;
    if (!locker) return false;
    if (!s_head.Of(locker, off, mask)) {
        if (!g_saidNoHead) UE_LOGW("locker_contents: a locker's head does not read -- heads are not told");
        g_saidNoHead = true;
        return false;
    }
    byte = static_cast<uint8_t*>(locker) + off;
    return true;
}

// A plain bool the locker's graph reads and no function of the game's sets: written as the gamemode writes it.
void SetHead(void* locker, bool on) {
    uint8_t* byte = nullptr;
    uint8_t mask = 0;
    if (!HeadBit(locker, byte, mask)) return;
    *byte = on ? static_cast<uint8_t>(*byte | mask) : static_cast<uint8_t>(*byte & ~mask);
}

bool Opened(void* locker) {
    bool open = false;
    return DB::TryReadOpened(locker, open) && open;
}

float Apart2(const FVector& a, const FVector& b) {
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    return dx * dx + dy * dy + dz * dz;
}

void* LockerAt(const FVector& at) {
    struct Best {
        FVector at;
        void* locker = nullptr;
        float d2 = kSameCm * kSameCm;
    } best{at};
    ForEachLocker(
        [](void* ctx, void* locker) {
            Best& b = *static_cast<Best*>(ctx);
            FVector p{};
            if (!E::TryGetActorLocation(locker, p) || Apart2(p, b.at) > b.d2) return;
            b.d2 = Apart2(p, b.at);
            b.locker = locker;
        },
        &best);
    return best.locker;
}

// ---- the host ----

void Send(uint32_t cue, const FVector& at, int slot) {
    N::EventCuePayload p{};
    p.cueId = cue;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    coop::event_cue_sync::SendTo(p, slot);
}

// The word about the actor at its place, to every client or to `slot`.
void Tell(uint32_t cue, void* actor, int slot) {
    FVector at{};
    if (!E::TryGetActorLocation(actor, at)) {
        UE_LOGW("locker_contents: cue %u has no place to name -- not sent", cue);
        return;
    }
    Send(cue, at, slot);
}

void CollectHeads(std::vector<void*>& out) {
    ForEachLocker(
        [](void* ctx, void* locker) {
            if (HasHead(locker)) static_cast<std::vector<void*>*>(ctx)->push_back(locker);
        },
        &out);
}

// The dice throw once an hour of play: the lockers with a head are read before and after, and a new one is told.
sg::Verdict OnDicePre(const sg::Call&) {
    g_headsBeforeDice.clear();
    if (HostTells()) CollectHeads(g_headsBeforeDice);
    return sg::Verdict::Run;
}

void OnDicePost(const sg::Call&) {
    if (!HostTells()) return;
    std::vector<void*> now;
    CollectHeads(now);
    for (void* locker : now) {
        if (std::find(g_headsBeforeDice.begin(), g_headsBeforeDice.end(), locker) != g_headsBeforeDice.end()) continue;
        Tell(kCueHead, locker, -1);
        UE_LOGI("locker_contents: the host's dice left a head in a locker");
    }
}

// A locker's opening spends its head inside the call, a guest's mirrored opening too: a head before and none after is told.
sg::Verdict OnOpenPre(const sg::Call& c) {
    if (HostTells() && DB::IsLocker(c.object) && HasHead(c.object)) g_opening.Set(c.object);
    return sg::Verdict::Run;
}

void OnOpenPost(const sg::Call& c) {
    if (!g_opening.Is(c.object)) return;
    g_opening.Reset();
    if (!HostTells() || HasHead(c.object)) return;
    Tell(kCueHeadGone, c.object, -1);
    UE_LOGI("locker_contents: a head in a locker was spent");
}

// A guest's own copy of a corpse begins play too: the word is the host's alone.
void OnCorpsePost(const sg::Call& c) {
    if (!Is(N::Role::Host)) return;
    g_corpsesBorn.emplace_back().Set(c.object);
    if (!HostTells()) return;
    Tell(kCueCorpse, c.object, -1);
    UE_LOGI("locker_contents: a corpse lies in a locker");
}

// ---- a client ----

void* BearAt(void* locker, const wchar_t* className) {
    void* cls = ue_wrap::object_index::ClassByName(className);
    if (!cls) cls = R::FindClass(className);
    FVector at{};
    ue_wrap::FRotator rot{};
    if (!cls || !E::TryGetActorLocation(locker, at) || !E::TryGetActorRotation(locker, rot)) return nullptr;
    void* const actor = E::BeginDeferredSpawn(cls, at, rot);
    return actor && E::FinishDeferredSpawn(actor, at, rot) ? actor : nullptr;
}

void* ObjField(void* obj, const wchar_t* name) {
    const int32_t off = R::FindPropertyOffset(R::ClassOf(obj), name);
    void* v = nullptr;
    if (off >= 0) std::memcpy(&v, static_cast<const uint8_t*>(obj) + off, sizeof(v));
    return v && R::IsLive(v) ? v : nullptr;
}

void Apply(uint32_t cue, void* locker) {
    switch (cue) {
    case kCueHead:
        SetHead(locker, true);
        UE_LOGI("locker_contents: the host's head waits in the same locker here");
        return;
    case kCueHeadGone:
        // The door's own opening has spent it here, or is about to: on a closed locker the door's word follows and its
        // `open` spends the head with the scare. An open one that still holds it is spent as that opening would have.
        if (!HasHead(locker)) return;
        if (!Opened(locker)) {
            UE_LOGI("locker_contents: the host's head is spent and the locker is closed here -- the door spends it");
            return;
        }
        SetHead(locker, false);
        // Another player's opening: the scare's sound, 2D in the game, is heard at the locker.
        coop::sound_relay::RunForOther(locker, "locker", [&] { return BearAt(locker, kScare); });
        UE_LOGI("locker_contents: the host's head is spent, and the door did not spend it here -- taken out");
        return;
    default: {
        void* const corpse = BearAt(locker, kCorpse);
        void* const sound = corpse && cue == kCueCorpseStands ? ObjField(corpse, L"Audio") : nullptr;
        if (sound) ue_wrap::component_calls::CallParamlessNamed(sound, L"Stop");
        if (corpse) UE_LOGI("locker_contents: the host's corpse lies in the same locker here");
        else        UE_LOGW("locker_contents: the host's corpse could not be made here");
        return;
    }
    }
}

}  // namespace

void ForEachLocker(void (*fn)(void* ctx, void* locker), void* ctx) {
    for (const wchar_t* name : kLockers) WI::ForEach(name, fn, ctx);
}

bool HasHead(void* locker) {
    uint8_t* byte = nullptr;
    uint8_t mask = 0;
    return HeadBit(locker, byte, mask) && (*byte & mask) != 0;
}

void Install(N::Session* session) {
    g_session = session;
    if (g_watchTried) return;
    g_watchTried = true;
    // A refusal is final for this game build: one attempt, the outcome said once.
    if (!sg::WatchName(kRowTickerLockerhead, kTagDice, &OnDicePre, &OnDicePost))
        UE_LOGE("locker_contents: the watch on the lockers' dice was refused -- a new head reaches joiners alone");
    if (!sg::WatchName(kRowOpen, kTagOpen, &OnOpenPre, &OnOpenPost))
        UE_LOGE("locker_contents: the watch on the lockers' opening was refused -- a spent head is not told");
    if (!sg::WatchName(kRowCorpseBorn, kTagCorpse, nullptr, &OnCorpsePost))
        UE_LOGE("locker_contents: the watch on the corpse was refused -- a new corpse reaches joiners alone");
}

void SendJoin(int slot) {
    if (!Is(N::Role::Host) || slot <= 0) return;
    Send(kCueList, FVector{}, slot);
    std::vector<void*> heads, corpses;
    CollectHeads(heads);
    WI::ForEach(kCorpse, [](void* ctx, void* c) { static_cast<std::vector<void*>*>(ctx)->push_back(c); }, &corpses);
    // A corpse born a tick before this join is not in the index yet: the word about it went before this list began.
    for (const CachedObjRef& born : g_corpsesBorn) {
        void* const c = born.Get();
        if (c && std::find(corpses.begin(), corpses.end(), c) == corpses.end()) corpses.push_back(c);
    }
    for (void* locker : heads) Tell(kCueHead, locker, slot);
    for (void* corpse : corpses) Tell(kCueCorpseStands, corpse, slot);
    if (!heads.empty() || !corpses.empty())
        UE_LOGI("locker_contents: slot %d joined: %zu head(s) and %zu corpse(s) sent to it", slot, heads.size(), corpses.size());
}

bool OnCue(const N::EventCuePayload& p) {
    if (p.cueId < kCueHead || p.cueId > kCueList) return false;
    if (!Is(N::Role::Client) || Struck()) return true;
    if (p.cueId == kCueList) {
        g_listed = true;
        return true;
    }
    // A client that changed worlds announces the next one, and until the host reads that it still sends this client each
    // change. The list tells those again, and a corpse told twice would be two.
    if (!g_listed) return true;
    void* locker = LockerAt(FVector{p.x, p.y, p.z});
    if (locker && !coop::net_pump::IsInAnnouncedWorld(locker)) locker = nullptr;
    if (!locker) {
        UE_LOGW("locker_contents: this world has no locker at (%.0f,%.0f,%.0f) -- cue %u dropped", p.x, p.y, p.z, p.cueId);
        return true;
    }
    Apply(p.cueId, locker);
    return true;
}

void OnClientWorldReady() { g_listed = false; }

void OnDisconnect() {
    g_headsBeforeDice.clear();
    g_opening.Reset();
    g_corpsesBorn.clear();
    g_listed = false;
    g_saidNoHead = false;
    g_session = nullptr;
}

}  // namespace coop::locker_contents_sync
