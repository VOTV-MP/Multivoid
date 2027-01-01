// coop/interactables/laptop_camera_client.cpp -- see laptop_camera_client.h.

#include "laptop_camera_client.h"  // co-located private header (src tree, not include/)

#include "coop/interactables/interactable_sync.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"

#include "ue_wrap/core/cached_obj_ref.h"

#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace coop::laptop_camera::client {
namespace {

namespace IS = coop::interactable_sync;
namespace wire = words::wire;
using words::Payload;

// The host's last word of one camera.
struct Kept {
    Payload               word{};
    ue_wrap::CachedObjRef applied;        // the camera it was written to
    bool                  join = false;   // the joiner's seed is in it
    bool                  missing = false;
    uint64_t              missingAt = 0;  // the first index pass that did not hold the camera
};
// A change of a camera that had no key yet.
struct Held {
    ue_wrap::CachedObjRef cam;
    uint8_t               bits = 0;
    uint64_t              at = 0;  // the index pass it was made at
};

words::WordQueue        g_own;  // the reports not sent yet
coop::net::IntentBucket g_pace;
uint32_t     g_nextNumber = 1;
uint32_t     g_litAsked = 0;  // the newest report of the lit key not answered yet, and each camera's below
std::unordered_map<std::wstring, uint32_t> g_asked;
std::wstring g_hostLit;
std::unordered_map<std::wstring, Kept> g_kept;
std::unordered_set<std::wstring>       g_joinApplied;
std::vector<Held> g_held;
bool         g_pickHeld = false;  // the lit camera is this peer's pick and had no key
uint64_t     g_pickAt = 0;
uint32_t     g_applied = 0;

bool LitPending() { return g_litAsked != 0 || g_pickHeld || g_own.HasLit(); }

// A report of this camera is owed or unanswered, so the host's word waits.
bool Pending(const std::wstring& key) { return g_asked.count(key) != 0 || g_own.HasCamera(key); }

void Drain(coop::net::Session& s) {
    if (g_own.Empty()) return;
    const uint64_t now = coop::net::NowMs();
    while (!g_own.Empty() && g_pace.Take(words::kSendBudget, now)) {
        const words::Queued& q = g_own.At(0);
        Payload p = q.word;
        p.number = g_nextNumber++;
        if (!s.SendReliableToSlot(0, coop::net::ReliableKind::LaptopCameraReport, &p, sizeof(p))) return;
        if (p.what == wire::kWhatLit) g_litAsked = p.number;
        else g_asked[q.key] = p.number;
        g_own.Erase(0);
    }
}

bool Report(coop::net::Session& s, const Payload& word) {
    if (!g_own.Push(word)) return false;
    Drain(s);
    return true;
}

bool ReportCamera(coop::net::Session& s, const std::wstring& key, void* cam, uint8_t bits) {
    Payload p;
    if (!words::CameraWord(key, cam, p)) return false;
    p.changed = bits;
    return Report(s, p);
}

void TakeHostLit() {
    words::TakeLit(g_hostLit);
    words::Sweep();
    ++g_applied;
}

void ApplyKept(const std::wstring& key, Kept& k, void* cam) {
    words::ApplyAim(cam, k.word);
    words::ApplyName(cam, k.word);
    k.applied.Set(cam);
    if (k.join) g_joinApplied.insert(key);
    ++g_applied;
}

// The words whose camera is here and has not had them, and the ones whose camera will not come.
void ApplyKeptWords() {
    for (auto it = g_kept.begin(); it != g_kept.end();) {
        Kept& k = it->second;
        if (void* cam = IS::ResolveCamera(it->first)) {
            k.missing = false;
            if (!k.applied.Is(cam) && !Pending(it->first)) ApplyKept(it->first, k, cam);
        } else if (!k.missing) {
            k.missing = true;
            k.missingAt = IS::CameraIndexPasses();
        } else if (IS::CameraWaitSettled(k.missingAt)) {
            it = g_kept.erase(it);
            continue;
        }
        ++it;
    }
}

void TakeHostCamera(const Payload& p) {
    const std::wstring key = coop::net::StringFromWireKey(p.key);
    if (key.empty()) return;
    if (p.number != 0) {
        const auto asked = g_asked.find(key);
        if (asked != g_asked.end() && asked->second == p.number) g_asked.erase(asked);
    }
    if (p.flags & wire::kFlagAbsent) return;  // no state: the count alone is cleared
    Kept& k = g_kept[key];
    k.word = p;
    k.applied.Reset();
    k.missing = false;
    k.join = k.join || (p.flags & wire::kFlagJoin) != 0;
    if (Pending(key)) return;
    if (void* cam = IS::ResolveCamera(key)) ApplyKept(key, k, cam);
}

// This peer's own pick not answered yet follows its camera to the key that camera has now; one whose camera gets no key
// ends, and the host's lit camera is this peer's again.
void FollowPick(coop::net::Session& s) {
    std::wstring key;
    if (LitPending() && words::LitMoved(key)) {
        words::RekeyLit(key);
        g_pickHeld = false;
        Report(s, words::LitWord(key));
    } else if (g_pickHeld && (!words::LitActor() || IS::CameraWaitSettled(g_pickAt))) {
        g_pickHeld = false;
        if (!LitPending()) TakeHostLit();
    }
}

// The changes whose camera has a key now become reports; one whose camera is gone, or gets no key, is dropped.
void ReportHeld(coop::net::Session& s) {
    for (auto it = g_held.begin(); it != g_held.end();) {
        void* cam = it->cam.Get();
        const std::wstring key = cam ? IS::CameraKey(cam) : std::wstring();
        if (!key.empty()) {
            ReportCamera(s, key, cam, it->bits);
        } else if (cam && !IS::CameraWaitSettled(it->at)) {
            ++it;
            continue;
        }
        it = g_held.erase(it);
    }
}

void Keep(void* cam, uint8_t bit) {
    for (Held& h : g_held) {
        if (!h.cam.Is(cam)) continue;
        h.bits |= bit;
        return;
    }
    Held h;
    h.cam.Set(cam);
    h.bits = bit;
    h.at = IS::CameraIndexPasses();
    g_held.push_back(h);
}

void Forget() {
    g_own.Clear();
    g_pace.Reset();
    g_litAsked = 0;
    g_asked.clear();
    g_hostLit.clear();
    g_kept.clear();
    g_joinApplied.clear();
    g_held.clear();
    g_pickHeld = false;
}

}  // namespace

void OnState(const Payload& p) {
    if (p.what == wire::kWhatCamera) {
        TakeHostCamera(p);
    } else if (p.what == wire::kWhatLit) {
        if (p.number != 0 && p.number == g_litAsked) g_litAsked = 0;
        if (p.flags & wire::kFlagAbsent) return;
        g_hostLit = coop::net::StringFromWireKey(p.key);
        // A word that crossed this peer's own pick waits for that pick's answer.
        if (!LitPending()) TakeHostLit();
    }
}

void Pick(coop::net::Session& s, void* cam) {
    if (!s.connected()) return;
    const std::wstring key = IS::CameraKey(cam);
    words::PickLit(cam, key);
    words::Sweep();
    g_pickHeld = key.empty();
    if (g_pickHeld) {
        g_pickAt = IS::CameraIndexPasses();
        words::AskForKey(cam);
        return;
    }
    Report(s, words::LitWord(key));
}

bool Changed(coop::net::Session& s, void* cam, uint8_t bit) {
    if (!s.connected()) return false;
    const std::wstring key = IS::CameraKey(cam);
    if (!key.empty()) return ReportCamera(s, key, cam, bit);
    Keep(cam, bit);
    words::AskForKey(cam);
    return true;
}

void OnLoadData(void* cam) {
    if (g_kept.empty()) return;
    const std::wstring key = IS::CameraKey(cam);
    if (key.empty()) return;  // not indexed yet: the pass that indexes it applies the word
    const auto it = g_kept.find(key);
    if (it != g_kept.end() && !Pending(key)) ApplyKept(key, it->second, cam);
}

void Tick(coop::net::Session& s) { Drain(s); }

void OnIndexed(coop::net::Session& s) {
    FollowPick(s);
    words::Sweep();
    ReportHeld(s);  // ahead of the kept words: a change made here is pending before one could be written over it
    ApplyKeptWords();
}

void OnWorldChange() { Forget(); }

void OnDisconnect() {
    Forget();
    g_nextNumber = 1;
}

uint32_t Applied() { return g_applied; }
uint32_t HeldForKey() { return static_cast<uint32_t>(g_held.size()) + (g_pickHeld ? 1u : 0u); }
bool JoinWordApplied(const std::wstring& key) { return g_joinApplied.count(key) != 0; }
uint32_t Waiting() {
    return static_cast<uint32_t>(g_own.Size() + (g_litAsked != 0 ? 1 : 0) + g_asked.size()) + HeldForKey();
}

}  // namespace coop::laptop_camera::client
