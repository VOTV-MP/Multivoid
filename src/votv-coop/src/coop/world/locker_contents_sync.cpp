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
#include "coop/props/join_membership_sweep.h"
#include "coop/session/net_pump.h"  // IsInAnnouncedWorld

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/world_instances.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace coop::locker_contents_sync {
namespace {

namespace N = coop::net;
namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
namespace WI = ue_wrap::world_instances;
namespace sg = ue_wrap::script_gate;
using ue_wrap::CachedObjRef;
using ue_wrap::FVector;

constexpr const wchar_t* kLockers[] = {L"locker_C", L"locker_personal_C", L"locker_death_C"};
constexpr const wchar_t* kCorpse = L"lockerCorpse_C";
constexpr const wchar_t* kScare = L"lockerguy_C";
UE_FACT_FN(kRowTickerLockerhead, "locker_contents_sync", L"mainGamemode_C", L"ticker_lockerhead", Declared);
constexpr int kTag = 0x4C4B4852;           // 'LKHR'
constexpr float kSameCm = 10.f;            // a cue's locker stands within this of its place
constexpr uint64_t kLookEveryMs = 250;
constexpr uint64_t kWaitMs = 30000;        // a cue waits this long for its locker to be in the world
constexpr uint64_t kDoorFirstMs = 2000;    // a spent head waits this long for the door's own word, which spends it here too

N::Session* g_session = nullptr;
uint64_t g_nextLook = 0;
bool g_watchTried = false;

struct Held {
    CachedObjRef actor;
    FVector at{};
};
std::vector<Held> g_heads, g_corpses;   // HOST: what the clients have been told

struct Word {
    uint32_t cue;
    FVector at;
    uint64_t due;     // not before
    uint64_t until;   // dropped after
};
std::vector<Word> g_words;   // CLIENT
bool g_listed = false;       // CLIENT: the host's list for the announced world has started
bool g_boardsOwed = false;   // CLIENT: the lockers of the announced world are yet to be tied to their boards

bool Is(N::Role role) { return g_session && g_session->running() && g_session->role() == role; }

// [dev] locker_drill=red: the host's words are dropped, as before the lane was written.
bool Struck() {
    static const bool s_red = coop::config::ResolveEnum(::coop::config_registry::rows::locker_drill) == "red";
    return s_red;
}

bool HeadBit(void* locker, uint8_t*& byte, uint8_t& mask) {
    int32_t off = -1;
    if (!locker || !R::FindBoolProperty(R::ClassOf(locker), L"head", off, mask) || off < 0) return false;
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
    int32_t off = -1;
    uint8_t mask = 0;
    return R::FindBoolProperty(R::ClassOf(locker), L"opened", off, mask) && off >= 0 &&
           (static_cast<const uint8_t*>(locker)[off] & mask) != 0;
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

void Send(uint32_t cue, const FVector& at, int slot, int skip) {
    N::EventCuePayload p{};
    p.cueId = cue;
    p.x = at.X;
    p.y = at.Y;
    p.z = at.Z;
    if (slot >= 0) g_session->SendReliableToSlot(slot, N::ReliableKind::EventCue, &p, sizeof(p));
    else if (g_session->connected()) g_session->SendReliable(N::ReliableKind::EventCue, &p, sizeof(p), skip);
}

bool Knows(const std::vector<Held>& list, void* actor) {
    return std::any_of(list.begin(), list.end(), [actor](const Held& h) { return h.actor.Is(actor); });
}

// What changed since the last look, told to every client but `skip`.
void Look(int skip) {
    for (size_t i = 0; i < g_heads.size();) {
        void* const locker = g_heads[i].actor.Get();
        if (locker && HasHead(locker)) {
            ++i;
            continue;
        }
        if (locker) {
            Send(kCueHeadGone, g_heads[i].at, -1, skip);
            UE_LOGI("locker_contents: the head in the locker at (%.0f,%.0f,%.0f) was spent", g_heads[i].at.X, g_heads[i].at.Y,
                    g_heads[i].at.Z);
        }
        g_heads.erase(g_heads.begin() + static_cast<ptrdiff_t>(i));   // or it left with its world
    }
    g_corpses.erase(std::remove_if(g_corpses.begin(), g_corpses.end(), [](const Held& h) { return !h.actor.Alive(); }),
                    g_corpses.end());

    static std::vector<void*> s_found;
    const auto take = [skip](std::vector<Held>& list, uint32_t cue, const char* what) {
        for (void* actor : s_found) {
            Held h;
            if (Knows(list, actor) || !E::TryGetActorLocation(actor, h.at)) continue;
            h.actor.Set(actor);
            list.push_back(h);
            Send(cue, h.at, -1, skip);
            UE_LOGI("locker_contents: the host's dice left a %s in the locker at (%.0f,%.0f,%.0f)", what, h.at.X, h.at.Y, h.at.Z);
        }
    };
    s_found.clear();
    ForEachLocker([](void*, void* locker) { if (HasHead(locker)) s_found.push_back(locker); }, nullptr);
    take(g_heads, kCueHead, "head");
    s_found.clear();
    WI::ForEach(kCorpse, [](void*, void* corpse) { s_found.push_back(corpse); }, nullptr);
    take(g_corpses, kCueCorpse, "corpse");
}

// The dice were thrown: a head they left is told now, before anyone can open its locker between two looks and spend it.
void OnDicePost(const sg::Call&) {
    if (Is(N::Role::Host)) Look(-1);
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
        // The door's own opening has spent it here by now. A locker whose door is mirrored without it (a trigger-wired one,
        // ue_wrap/devices/door_box) still holds it: spent as that opening would have.
        if (!HasHead(locker)) return;
        SetHead(locker, false);
        if (Opened(locker)) BearAt(locker, kScare);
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

void ApplyWords(uint64_t now) {
    if (g_words.empty()) return;
    std::vector<Word> words;
    words.swap(g_words);
    for (const Word& w : words) {
        void* locker = now < w.due ? nullptr : LockerAt(w.at);
        // A world not announced yet takes nothing: the host sends it every head and corpse after the announce.
        if (locker && !coop::net_pump::IsInAnnouncedWorld(locker)) locker = nullptr;
        if (locker) Apply(w.cue, locker);
        else if (now < w.until) g_words.push_back(w);
        else UE_LOGW("locker_contents: this world has no locker at (%.0f,%.0f,%.0f) -- cue %u dropped", w.at.X, w.at.Y, w.at.Z, w.cue);
    }
}

// CLIENT: a locker finds the boards its save names once, as the world loads; one that looked before the host's boards were
// here is open to a guest and shut to everyone else. The game's own search is run again, on a locker that found none.
void TieBoards() {
    int tied = 0;
    ForEachLocker([](void* ctx, void* locker) {
        void* const cls = R::ClassOf(locker);
        const int32_t keys = R::FindPropertyOffset(cls, L"BlockedbyPlanks_Keys"), by = R::FindPropertyOffset(cls, L"blockedBy");
        if (keys < 0 || by < 0) return;
        ue_wrap::field_io::TArrayView named{};
        int32_t held = 0;
        std::memcpy(&named, static_cast<uint8_t*>(locker) + keys, sizeof(named));
        std::memcpy(&held, static_cast<uint8_t*>(locker) + by, sizeof(held));
        if (named.num <= 0 || held != 0 || !ue_wrap::component_calls::CallParamlessNamed(locker, L"intComs_propRenderer_finishProps")) return;
        std::memcpy(&held, static_cast<uint8_t*>(locker) + by, sizeof(held));
        if (held > 0) ++*static_cast<int*>(ctx);
    }, &tied);
    UE_LOGI("locker_contents: %d locker(s) tied to their boards again", tied);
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
    if (!sg::WatchName(kRowTickerLockerhead, kTag, nullptr, &OnDicePost))
        UE_LOGE("locker_contents: the watch on the lockers' dice was refused -- a head spent before the next look is not shared");
}

void Tick() {
    const uint64_t now = ::GetTickCount64();
    if (now < g_nextLook) return;
    g_nextLook = now + kLookEveryMs;
    if (Is(N::Role::Host)) Look(-1);
    if (!Is(N::Role::Client)) return;
    ApplyWords(now);
    if (!g_boardsOwed || !coop::join_membership_sweep::HasLoadTailQuiesced()) return;
    g_boardsOwed = false;
    if (!Struck()) TieBoards();
}

void SendJoin(int slot) {
    if (!Is(N::Role::Host) || slot <= 0) return;
    Send(kCueList, FVector{}, slot, -1);
    Look(slot);   // what no look has seen yet goes to the others now, and to the joiner below, once
    for (const Held& h : g_heads) Send(kCueHead, h.at, slot, -1);
    for (const Held& h : g_corpses) Send(kCueCorpseStands, h.at, slot, -1);
    if (!g_heads.empty() || !g_corpses.empty())
        UE_LOGI("locker_contents: slot %d joined: %zu head(s) and %zu corpse(s) sent to it", slot, g_heads.size(), g_corpses.size());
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
    const uint64_t now = ::GetTickCount64();
    const uint64_t due = p.cueId == kCueHeadGone ? now + kDoorFirstMs : now;
    if (g_words.size() < 256) g_words.push_back(Word{p.cueId, FVector{p.x, p.y, p.z}, due, due + kWaitMs});
    g_nextLook = 0;   // the next tick takes it, ahead of the locker's own opening
    return true;
}

void OnClientWorldReady() {
    g_words.clear();
    g_listed = false;
    g_boardsOwed = true;
}

void OnDisconnect() {
    g_heads.clear();
    g_corpses.clear();
    g_words.clear();
    g_listed = false;
    g_boardsOwed = false;
    g_nextLook = 0;
    g_session = nullptr;
}

}  // namespace coop::locker_contents_sync
