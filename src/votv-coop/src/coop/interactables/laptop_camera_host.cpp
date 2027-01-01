// coop/interactables/laptop_camera_host.cpp -- see laptop_camera_host.h.

#include "laptop_camera_host.h"  // co-located private header (src tree, not include/)

#include "coop/interactables/device_occupancy.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/moderation/mute.h"
#include "coop/net/host_alone.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
#include "coop/text/name_filter.h"  // IsDeniedInName
#include "coop/text/utf8_codec.h"   // DecodeCodepoint

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/walk_timer.h"
#include "ue_wrap/devices/security_camera.h"

#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace coop::laptop_camera::host {
namespace {

namespace SC = ue_wrap::security_camera;
namespace IS = coop::interactable_sync;
namespace DO = coop::device_occupancy;
namespace wire = words::wire;
using words::Payload;

// What one sender's reports are judged at: a burst after a network stall lands at once.
constexpr coop::net::IntentBudget kJudgeBudget{4.0f, 20.0f};
constexpr float kAimBound = 360.f;
constexpr uint8_t kNobody = 0xFF;
constexpr int kSlots = static_cast<int>(coop::net::kMaxPeers);

// One peer's reports not judged yet.
struct Peer {
    words::WordQueue        reports;
    coop::net::IntentBucket pace;
};
// A camera of the last pass, and the name last sent of it.
struct Told {
    ue_wrap::CachedObjRef actor;
    std::wstring          name;
};

words::WordQueue        g_own;  // the host's own words
coop::net::IntentBucket g_ownPace;
coop::roster_ledger::PerSlotState<Peer> g_peers;
std::unordered_map<std::wstring, Told> g_told;
uint8_t  g_lastHolder = kNobody;  // the last player seen holding the PC
bool     g_litByGuest = false;    // the lit camera is a guest's pick
bool     g_unswept = false;       // a pick made alone: noted, and no camera set to it
bool     g_pickHeld = false;      // the lit camera is the host's own pick and had no key: not told yet
uint64_t g_pickAt = 0;            // the index pass it was made at
uint32_t g_leftSlots = 0;         // the slots that had a player who left ([dev] camera_join_off)
uint32_t g_judged = 0;

bool Send(coop::net::Session& s, int slot, const Payload& word) {
    return s.SendReliableToSlot(slot, coop::net::ReliableKind::LaptopCameraState, &word, sizeof(word));
}

// `word` to one client with its report's number.
void SendTo(coop::net::Session& s, int slot, Payload word, uint32_t number) {
    word.number = number;
    Send(s, slot, word);
}

// `word` to every client in the world, the sender's copy with its report's number and the others' with 0. One still
// loading has it from its seed: waiting for that one would hold the word back from all. False when a send was refused.
bool Answer(coop::net::Session& s, Payload word, int sender, uint32_t number) {
    bool sent = true;
    for (int slot = 1; slot < kSlots; ++slot) {
        if (!s.IsSlotWorldReady(slot)) continue;
        word.number = slot == sender ? number : 0;
        sent = Send(s, slot, word) && sent;
    }
    return sent;
}

// The number alone, no state: what the report asked for is not here, or a [dev] red holds the word back.
void SendAbsent(coop::net::Session& s, int slot, const Payload& report) {
    Payload p{};
    p.what = report.what;
    p.flags = wire::kFlagAbsent;
    p.key = report.key;
    SendTo(s, slot, p, report.number);
}

// The name last sent of a camera, for the cursed camera's night roll.
void NoteName(const std::wstring& key, void* cam) {
    const auto told = g_told.find(key);
    if (told != g_told.end()) SC::ReadName(cam, told->second.name);
}

// The host's own word of a camera, to every client. False when a send was refused.
bool FanCamera(coop::net::Session& s, const std::wstring& key, void* cam) {
    Payload p;
    if (!words::CameraWord(key, cam, p)) return true;
    NoteName(key, cam);
    return Answer(s, p, -1, 0);
}

bool SendOwn(coop::net::Session& s, const words::Queued& q) {
    if (q.word.what == wire::kWhatLit) {
        if (words::LightOff() || g_pickHeld) return true;  // a camera picked since without a key is told when it has one
        return Answer(s, words::LitWord(words::LitKey()), -1, 0);
    }
    if (words::Held(q.word.changed)) {
        UE_LOGI("laptop_camera: [dev] the host's own change of a camera held back");
        return true;
    }
    void* cam = IS::ResolveCamera(q.key);
    return !cam || FanCamera(s, q.key, cam);
}

void DrainOwn(coop::net::Session& s) {
    if (g_own.Empty()) return;
    const uint64_t now = coop::net::NowMs();
    while (!g_own.Empty() && g_ownPace.Take(words::kSendBudget, now)) {
        if (!SendOwn(s, g_own.At(0))) return;  // refused: it stays for the next token
        g_own.Erase(0);
    }
}

// A change made elsewhere takes what it changes from the reports that still wait.
void StripPeers(const Payload& subject, uint8_t bits, int except) {
    for (int slot = 1; slot < kSlots; ++slot)
        if (slot != except) g_peers[slot].reports.Strip(subject, bits);
}

// The name of an admitted report, judged when it differs from the host's: what a player can type, from a player whose
// words are not muted.
void JudgeName(coop::net::Session& s, const Payload& p, void* cam, int sender) {
    if (p.nameLen > wire::kNameUnits) {
        words::Refuse(static_cast<uint8_t>(sender), "a camera name too long");
        return;
    }
    const std::wstring wanted = words::NameOf(p);
    std::wstring own;
    if (!SC::ReadName(cam, own) || own == wanted) return;
    for (size_t i = 0; i < wanted.size();) {
        uint32_t cp = 0;
        i += coop::text::DecodeCodepoint(wanted, i, &cp);
        if (coop::text::IsDeniedInName(cp)) {
            words::Refuse(static_cast<uint8_t>(sender), "a camera name with a character no name may hold");
            return;
        }
    }
    if (coop::moderation::mute::RefuseLine(s, sender)) return;  // it tells the sender; the answer brings the name back
    words::ApplyName(cam, p);
}

// A pick: taken when it was admitted and its camera is here; everyone hears of an admitted one, the sender alone of a
// refused one.
void JudgeLit(coop::net::Session& s, const words::Queued& q, int sender) {
    const bool admitted = q.word.changed != 0;
    if (admitted && IS::ResolveCamera(q.key)) {
        words::TakeLit(q.key);
        g_litByGuest = true;
        g_unswept = false;
        g_pickHeld = false;
        words::Sweep();
    }
    if (admitted) UE_LOGI("laptop_camera: slot %d's pick -- the lit camera is '%ls'", sender, words::LitKey().c_str());
    if (words::LightOff()) SendAbsent(s, sender, q.word);
    else if (admitted) Answer(s, words::LitWord(words::LitKey()), sender, q.word.number);
    else SendTo(s, sender, words::LitWord(words::LitKey()), q.word.number);
}

// A camera's report: the admitted bits are written where they pass, and the answer is what the camera holds then.
void JudgeCamera(coop::net::Session& s, const words::Queued& q, int sender) {
    const Payload& p = q.word;
    void* cam = IS::ResolveCamera(q.key);
    if (!cam) {
        SendAbsent(s, sender, p);
        return;
    }
    if (p.changed & wire::kChangedAim) {
        const auto fits = [](float v) { return std::isfinite(v) && std::fabs(v) <= kAimBound; };
        ue_wrap::ScopedWalkTimer timed{"laptop_camera:aim"};
        if (fits(p.rotX) && fits(p.rotY) && fits(p.zoom)) words::ApplyAim(cam, p);
        else words::Refuse(static_cast<uint8_t>(sender), "a camera aim out of range");
    }
    if (p.changed & wire::kChangedName) {
        ue_wrap::ScopedWalkTimer timed{"laptop_camera:name"};
        JudgeName(s, p, cam, sender);
    }
    Payload word;
    if (words::Held(p.changed)) {
        UE_LOGI("laptop_camera: [dev] slot %d's change of camera '%ls' judged and held back", sender, q.key.c_str());
        SendAbsent(s, sender, p);
    } else if (!words::CameraWord(q.key, cam, word)) {
        SendAbsent(s, sender, p);  // the sender does not wait for a word that cannot be read
    } else if (p.changed) {
        NoteName(q.key, cam);
        Answer(s, word, sender, p.number);
    } else {
        SendTo(s, sender, word, p.number);
    }
}

// A report waits for the camera it names, until the index settles that it will not come.
bool Judgeable(const words::Queued& q) {
    if (q.word.what == wire::kWhatLit && !q.word.changed) return true;  // a refused pick rests on no camera
    return q.key.empty() || IS::ResolveCamera(q.key) || IS::CameraWaitSettled(q.queuedAt);
}

void DrainPeers(coop::net::Session& s) {
    uint64_t now = 0;  // read once, and only when a report waits
    for (int slot = 1; slot < kSlots; ++slot) {
        Peer& peer = g_peers[slot];
        while (!peer.reports.Empty()) {
            size_t i = 0;
            while (i < peer.reports.Size() && !Judgeable(peer.reports.At(i))) ++i;
            if (i == peer.reports.Size()) break;
            if (now == 0) now = coop::net::NowMs();
            if (!peer.pace.Take(kJudgeBudget, now)) break;
            const words::Queued q = peer.reports.At(i);
            peer.reports.Erase(i);
            ++g_judged;
            if (q.word.what == wire::kWhatLit) JudgeLit(s, q, slot);
            else JudgeCamera(s, q, slot);
        }
    }
}

// The lit camera took another key (a kerfur's, at its creature's bind or release), or the host's own pick its first one:
// everyone follows it. A pick whose camera is gone, or gets no key, is told as none: no other peer can show it.
void FollowLit(coop::net::Session& s) {
    std::wstring key;
    if (words::LitMoved(key)) words::RekeyLit(key);
    else if (!g_pickHeld || (words::LitActor() && !IS::CameraWaitSettled(g_pickAt))) return;
    g_pickHeld = false;
    if (coop::net::HostAlone(s)) return;
    g_own.Push(words::LitWord(key));
    DrainOwn(s);
}

// A camera is told per actor: a key the last pass did not hold, or another actor under one, gets the camera's word,
// and the camera channels' own edge for its on / off and lamp (a bought camera is named before it has a key, and a
// kerfur's takes its key after a joiner's snapshot).
void TellNewCameras(coop::net::Session& s) {
    std::vector<std::pair<std::wstring, void*>> cams;
    IS::LiveCameras(cams);
    std::unordered_set<std::wstring> present;
    for (const auto& c : cams) {
        present.insert(c.first);
        Told& told = g_told[c.first];
        if (told.actor.Is(c.second)) continue;
        told.actor.Set(c.second);
        FanCamera(s, c.first, c.second);
        IS::OnCameraVerb(c.second);
    }
    for (auto it = g_told.begin(); it != g_told.end();) {
        if (present.count(it->first) == 0) it = g_told.erase(it);
        else ++it;
    }
}

void ForgetWaiting() {
    g_own.Clear();
    g_ownPace.Reset();
    g_lastHolder = kNobody;
    g_pickHeld = false;
    for (int slot = 0; slot < kSlots; ++slot) g_peers[slot] = Peer{};
}

}  // namespace

void OnReport(coop::net::Session&, const Payload& p, uint8_t sender) {
    if (p.what != wire::kWhatLit && p.what != wire::kWhatCamera) return;
    // The claim's holder, or the last one while nobody holds it: its word outran by its release, or kept for a key.
    const uint8_t holder = DO::HolderOf(words::kClaim);
    const bool admitted = holder == sender || (holder == kNobody && g_lastHolder == sender);
    if (admitted) g_lastHolder = sender;
    else words::Refuse(sender, "a camera report from a peer that does not hold the PC");
    // Queued, `changed` holds what was admitted: a refused report adds nothing to what waits.
    Payload word = p;
    if (!admitted) word.changed = 0;
    else if (p.what == wire::kWhatLit) word.changed = words::kPick;
    else word.changed &= wire::kChangedAim | wire::kChangedName;
    if (!g_peers[sender].reports.Push(word)) return;
    if (word.changed) StripPeers(word, word.changed, sender);
}

void Pick(coop::net::Session& s, void* cam) {
    const bool alone = coop::net::HostAlone(s);
    const std::wstring key = IS::CameraKey(cam);
    // A guest's pick left its camera lit: the host's own next pick puts it out, as the game does its previous one.
    if (alone && g_litByGuest) {
        void* was = words::LitActor();
        if (!was) was = IS::ResolveCamera(words::LitKey());
        if (was != cam) words::SetSpec(was, false);
    }
    g_litByGuest = false;
    g_unswept = alone;
    words::PickLit(cam, key);
    if (key.empty()) words::AskForKey(cam);
    g_pickHeld = !alone && key.empty();
    g_pickAt = IS::CameraIndexPasses();
    if (alone) return;  // the game's own way, quirks included
    StripPeers(words::LitWord(key), words::kPick, -1);
    words::Sweep();
    if (key.empty()) return;
    g_own.Push(words::LitWord(key));
    DrainOwn(s);
}

bool Changed(coop::net::Session& s, void* cam, uint8_t bit) {
    if (coop::net::HostAlone(s)) return false;
    const std::wstring key = IS::CameraKey(cam);
    if (key.empty()) {
        words::AskForKey(cam);  // its word is read when the index takes it
        return false;
    }
    const Payload subject = words::CameraSubject(key, bit);
    StripPeers(subject, bit, -1);
    if (!g_own.Push(subject)) return false;
    DrainOwn(s);
    return true;
}

// The cursed camera's night roll writes a name no verb announces.
void OnCursedTick(coop::net::Session& s, void* cam) {
    if (g_told.empty()) return;
    const std::wstring key = IS::CameraKey(cam);
    const auto it = g_told.find(key);
    std::wstring name;
    if (it == g_told.end() || !SC::ReadName(cam, name) || name == it->second.name) return;
    if (!words::Held(wire::kChangedName)) FanCamera(s, key, cam);
}

void Tick(coop::net::Session& s) {
    const uint8_t holder = DO::HolderOf(words::kClaim);
    if (holder != kNobody) g_lastHolder = holder;
    DrainOwn(s);
    DrainPeers(s);
}

void OnIndexed(coop::net::Session& s) {
    FollowLit(s);
    if (!coop::net::HostAlone(s)) words::Sweep();
    DrainPeers(s);
    TellNewCameras(s);
}

void QueueConnectBroadcastForSlot(coop::net::Session& s, int slot) {
    if (g_unswept) {  // the picks made alone reach the cameras once somebody else is here to see them
        g_unswept = false;
        words::Sweep();
    }
    if (words::JoinOff() && (g_leftSlots & (1u << slot)) != 0) {
        UE_LOGW("laptop_camera: [dev] camera_join_off -- nothing sent to slot %d", slot);
        return;
    }
    std::vector<std::pair<std::wstring, void*>> cams;
    IS::LiveCameras(cams);
    for (const auto& c : cams) {
        Payload word;
        if (!words::CameraWord(c.first, c.second, word)) continue;
        word.flags = wire::kFlagJoin;
        Send(s, slot, word);
    }
    Payload lit = words::LitWord(words::LitKey());
    lit.flags = wire::kFlagJoin;
    Send(s, slot, lit);
    UE_LOGI("laptop_camera: connect state -> slot %d (%zu camera(s), lit '%ls')", slot, cams.size(),
            words::LitKey().c_str());
}

void OnPeerLeft(int slot) {
    if (g_lastHolder == slot) g_lastHolder = kNobody;
    g_leftSlots |= 1u << slot;
    g_peers[slot] = Peer{};
}

void OnWorldChange() {
    ForgetWaiting();
    g_litByGuest = false;
    g_unswept = false;
    g_told.clear();
}

void OnDisconnect(coop::subsystems::DisconnectEdge edge) {
    ForgetWaiting();
    if (edge == coop::subsystems::DisconnectEdge::LastPeerLeft) return;  // the host keeps what it has lit and told
    g_litByGuest = false;
    g_unswept = false;
    g_told.clear();
    g_leftSlots = 0;
}

uint32_t Judged() { return g_judged; }

uint32_t Waiting() {
    size_t n = g_own.Size();
    for (int slot = 1; slot < kSlots; ++slot) n += g_peers[slot].reports.Size();
    return static_cast<uint32_t>(n);
}

}  // namespace coop::laptop_camera::host
