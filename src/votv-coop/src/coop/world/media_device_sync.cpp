// coop/world/media_device_sync.cpp -- see coop/world/media_device_sync.h.

#include "coop/world/media_device_sync.h"

#include "coop/interactables/atv_sync.h"  // an ATV radio's ATV, by its key
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_key_index.h"
#include "coop/props/remote_prop.h"  // KeyToWString

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/atv.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/media_device.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace coop::media_device_sync {
namespace {

namespace MD = ue_wrap::media_device;
namespace R = ue_wrap::reflection;
using Clock = std::chrono::steady_clock;

constexpr auto kPoll = std::chrono::milliseconds(250);
constexpr auto kHeartbeat = std::chrono::seconds(5);  // a late copy's time, a joiner's first state
constexpr auto kPredictFor = std::chrono::seconds(3);  // this client's own edit stands until the host has answered
constexpr uint8_t kOpenFree = 3;   // openLink calls for one state before the wait between them
constexpr auto kOpenWait = std::chrono::seconds(2);
constexpr auto kOpenWaitMax = std::chrono::seconds(60);

std::atomic<coop::net::Session*> g_session{nullptr};
Clock::time_point g_nextPoll{};

// HOST: what went out last.
struct Sent {
    MD::State state;
    Clock::time_point at{};
};
std::unordered_map<std::wstring, Sent> g_sent;
// HOST: a client's edit whose track is still opening, and the polls it has waited. An edit that does not come to Done in
// kEditPolls (a link that never opens, a TV with no cord) is dropped, and the host's own state stands and is sent.
struct Edit {
    MD::State state;
    uint16_t polls = 0;
};
constexpr uint16_t kEditPolls = 24;
std::unordered_map<std::wstring, Edit> g_edit;
// HOST: the last decision on each device, for LastSent (a joiner's one-off send is not in g_sent, which says what all were told).
std::unordered_map<std::wstring, SentRecord> g_last;
// HOST: the slots whose ready edge owes them every device, sent to them alone at the next poll.
uint32_t g_owed = 0;
static_assert(coop::net::kMaxPeers <= 32, "g_owed holds one bit per slot");

// CLIENT: the state this copy is moved to, and what the player's interface last read.
struct Want {
    MD::State state;
    Clock::time_point at{};
    Clock::time_point predictUntil{};
    bool have = false;
    bool warned = false;
    bool settled = false;   // this copy has come to the state it holds (or this peer cannot open it)
    bool laneMoved = false; // this lane moved the open device and it was unreadable (a track opening): the next reading is its
    // This copy's openLink calls for the state it holds that have not come to Done, and the earliest the next may run:
    // an open that never takes (a link this peer's player cannot reach) was asked again every poll, each one restarting
    // the track. Past kOpenFree the wait doubles from kOpenWait to kOpenWaitMax; a new state or a Done clears it.
    uint8_t opens = 0;
    Clock::time_point openAfter{};
    uint64_t openedFor = 0;   // the track those opens were for
    MD::State seen;
    bool seenAny = false;
};
std::unordered_map<std::wstring, Want> g_want;

uint32_t g_published = 0, g_edits = 0, g_applied = 0, g_missing = 0;
// What the media device drill reads (Counters): the rest of the lane's decisions, each counted where it is taken.
uint32_t g_sendsRefused = 0, g_editsRefused = 0, g_polls = 0, g_watching = 0;
uint64_t g_lastTrack = 0;

// [dev red] media_device_send_off (host): the host's state is never sent, so no copy follows it.
bool SendOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::media_device_send_off);
    return off;
}
// [dev red] media_device_edit_off (client): what the player changed through the interface is never asked of the host.
bool EditOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::media_device_edit_off);
    return off;
}

// An ATV's radio is a child actor of the ATV with no key of its own that names it on every peer; it is named by its
// ATV's key, which does.
constexpr const wchar_t* kAtvRadioPrefix = L"atv:";

std::wstring KeyOf(void* actor) {
    if (void* parent = ue_wrap::engine::ParentActorOf(actor)) {
        if (!ue_wrap::atv::IsAtv(parent)) return {};
        const std::wstring atv = ue_wrap::atv::GetKeyString(parent);
        return atv.empty() || atv == L"None" ? std::wstring{} : kAtvRadioPrefix + atv;
    }
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(actor);
    return key == L"None" ? std::wstring{} : key;
}

// The device a key names here: a keyed radio or TV, or the radio of the ATV an `atv:` key names.
void* FindDevice(const std::wstring& key) {
    const size_t n = std::char_traits<wchar_t>::length(kAtvRadioPrefix);
    if (key.compare(0, n, kAtvRadioPrefix) != 0) return coop::prop_key_index::Find(key);
    coop::atv_sync::TableView t;
    if (!coop::atv_sync::ReadTable(key.substr(n), t) || !t.actor) return nullptr;
    void* component = nullptr;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(t.actor), L"radio");
    if (off >= 0) std::memcpy(&component, static_cast<const uint8_t*>(t.actor) + off, sizeof(component));
    const int32_t child = component && R::IsLive(component) ? R::FindPropertyOffset(R::ClassOf(component), L"ChildActor") : -1;
    void* radio = nullptr;
    if (child >= 0) std::memcpy(&radio, static_cast<const uint8_t*>(component) + child, sizeof(radio));
    return radio && R::IsLive(radio) ? radio : nullptr;
}

std::vector<void*> g_classes;
uint64_t g_classVersion = ~uint64_t{0};

void Collect(std::vector<void*>& out) {
    struct Walk {
        void* world;
        std::vector<void*>* out;
    } walk{ue_wrap::world_identity::CurrentWorld(), &out};
    if (!walk.world) return;
    const uint64_t version = ue_wrap::object_index::ClassSetVersion();
    if (version != g_classVersion) {  // a TV's family is several classes, and the walk is by exact class
        g_classVersion = version;
        g_classes.clear();
        ue_wrap::object_index::ForEachClass(
            [](void*, void* cls, void*) {
                if (MD::IsDeviceClass(cls)) g_classes.push_back(cls);
            },
            nullptr);
    }
    for (void* cls : g_classes)
        ue_wrap::object_index::ForEachInstance(
            cls,
            [](void* ctx, void* obj, int32_t) {
                auto* w = static_cast<Walk*>(ctx);
                if (ue_wrap::world_identity::WorldOf(obj) == w->world) w->out->push_back(obj);
            },
            &walk);
}

coop::net::MediaDeviceStatePayload Encode(const std::wstring& key, const MD::State& state) {
    coop::net::MediaDeviceStatePayload p{};
    for (size_t i = 0; i < key.size() && i < sizeof(p.key.data); ++i)
        p.key.data[p.key.len++] = static_cast<char>(key[i]);  // save keys are ASCII
    p.track = state.track;
    p.ticks = state.ticks;
    p.playing = state.playing ? 1 : 0;
    p.mode = state.mode;
    p.channel = state.channel;
    p.volume = state.volume;
    p.brightness = state.brightness;
    p.squeezeX = state.squeezeX;
    p.squeezeY = state.squeezeY;
    return p;
}

MD::State Decode(const coop::net::MediaDeviceStatePayload& p) {
    MD::State state;
    state.track = p.track;
    state.ticks = p.ticks;
    state.playing = p.playing != 0;
    state.mode = p.mode;
    state.channel = p.channel;
    state.volume = p.volume;
    state.brightness = p.brightness;
    state.squeezeX = p.squeezeX;
    state.squeezeY = p.squeezeY;
    return state;
}

bool SameChoice(const MD::State& a, const MD::State& b) {
    return a.track == b.track && a.playing == b.playing && a.mode == b.mode && a.channel == b.channel &&
           a.volume == b.volume && a.brightness == b.brightness && a.squeezeX == b.squeezeX && a.squeezeY == b.squeezeY;
}

void Note(const std::wstring& key, const MD::State& state, bool keptBack) {
    g_last[key] = {state, g_published + g_sendsRefused, keptBack};
}

// A joiner's ready edge: this device's state to the owed slots alone, which no one else needs again.
void SendOwed(coop::net::Session& s, const std::wstring& key, const MD::State& state) {
    const coop::net::MediaDeviceStatePayload p = Encode(key, state);
    for (int slot = 1; slot < static_cast<int>(coop::net::kMaxPeers); ++slot) {
        if (!(g_owed & (1u << slot))) continue;
        if (SendOff()) {
            UE_LOGW("media_device_sync: [dev red] media_device_send_off -- '%ls' is NOT sent to slot %d's ready edge", key.c_str(), slot);
            ++g_sendsRefused;
            Note(key, state, true);
        } else if (s.SendReliableToSlot(slot, coop::net::ReliableKind::MediaDeviceState, &p, sizeof(p))) {
            ++g_published;
            Note(key, state, false);
        }
    }
}

void PollHost(coop::net::Session& s, const std::vector<void*>& radios, Clock::time_point now) {
    for (void* actor : radios) {
        const std::wstring key = KeyOf(actor);
        if (key.empty()) continue;
        // A client's edit that met a track still opening waits here, and what this copy reads until then is not the state.
        const auto edit = g_edit.find(key);
        if (edit != g_edit.end()) {
            if (MD::ApplyState(actor, edit->second.state) == MD::Apply::Waiting) {
                if (++edit->second.polls < kEditPolls) continue;
                UE_LOGW("media_device_sync: a client's edit of '%ls' did not come to its state in %u polls (the track did not open, "
                        "or a TV has no cord) -- dropped, this host's own state stands", key.c_str(), static_cast<unsigned>(kEditPolls));
            }
            g_edit.erase(edit);
        }
        MD::State state;
        const bool readable = MD::Read(actor, state);
        auto it = g_sent.find(key);
        if (g_owed) {   // an unreadable device (its track opening) is sent as it last was, and the change reaches all when it settles
            if (readable) SendOwed(s, key, state);
            else if (it != g_sent.end()) SendOwed(s, key, it->second.state);
        }
        if (!readable) continue;
        if (it != g_sent.end() && SameChoice(it->second.state, state) && (!state.playing || now - it->second.at < kHeartbeat))
            continue;
        const coop::net::MediaDeviceStatePayload p = Encode(key, state);
        if (SendOff()) {
            UE_LOGW("media_device_sync: [dev red] media_device_send_off -- '%ls' track=%llx is NOT sent", key.c_str(),
                    static_cast<unsigned long long>(state.track));
            g_sent[key] = {state, now};
            ++g_sendsRefused;
            Note(key, state, true);
            continue;
        }
        if (!s.SendReliable(coop::net::ReliableKind::MediaDeviceState, &p, sizeof(p))) continue;
        const bool changed = it == g_sent.end() || !SameChoice(it->second.state, state);
        g_sent[key] = {state, now};
        ++g_published;
        Note(key, state, false);
        if (changed)
            UE_LOGI("media_device_sync: '%ls' track=%llx playing=%d mode=%u -- MediaDeviceState sent (#%u)", key.c_str(),
                    static_cast<unsigned long long>(state.track), state.playing ? 1 : 0, state.mode, g_published);
    }
    g_owed = 0;
}

void PollClient(coop::net::Session& s, const std::vector<void*>& radios, Clock::time_point now) {
    void* const open = MD::DeviceWithOpenInterface(coop::players::Registry::Get().Local());
    for (void* actor : radios) {
        const std::wstring key = KeyOf(actor);
        if (key.empty()) continue;
        Want& want = g_want[key];
        MD::State read;
        const bool readable = MD::Read(actor, read);
        if (actor != open) {
            want.seenAny = false;
            want.laneMoved = false;
        } else if (readable) {  // while a track opens there is nothing to read, and the last reading stands
            // What this lane itself moved the copy to is not the player's edit: the reading after its own apply is adopted.
            if (want.laneMoved) {
                want.laneMoved = false;
            } else if (want.seenAny && !SameChoice(want.seen, read)) {
                const coop::net::MediaDeviceStatePayload p = Encode(key, read);
                if (EditOff()) {
                    UE_LOGW("media_device_sync: [dev red] media_device_edit_off -- '%ls' track=%llx is NOT asked of the host",
                            key.c_str(), static_cast<unsigned long long>(read.track));
                    ++g_editsRefused;
                } else if (s.SendReliableToSlot(0, coop::net::ReliableKind::MediaDeviceState, &p, sizeof(p))) {
                    ++g_edits;
                }
                want.state = read;
                want.at = now;
                want.have = true;
                want.settled = false;
                want.predictUntil = now + kPredictFor;
                UE_LOGI("media_device_sync: '%ls' changed here, track=%llx playing=%d mode=%u -- MediaDeviceState sent (#%u)", key.c_str(),
                        static_cast<unsigned long long>(read.track), read.playing ? 1 : 0, read.mode, g_edits);
            }
            want.seen = read;
            if (!want.seenAny) ++g_watching;
            want.seenAny = true;
        }
        if (!want.have || now < want.predictUntil) continue;
        MD::State target = want.state;
        if (target.playing)
            target.ticks += std::chrono::duration_cast<std::chrono::microseconds>(now - want.at).count() * 10;
        if (now < want.openAfter) continue;
        bool opened = false;
        const MD::Apply result = MD::ApplyState(actor, target, &opened);
        want.settled = result != MD::Apply::Waiting;
        if (actor == open) {   // the copy this lane just moved: what it reads now is its own, and never the player's edit
            MD::State after;
            if (MD::Read(actor, after)) want.seen = after;
            else if (opened) want.laneMoved = true;   // an open it started: a wait on the player's own pick moved nothing
        }
        if (opened && ++want.opens > kOpenFree) {
            const int doublings = std::min<int>(want.opens - kOpenFree - 1, 5);
            const auto wait = std::min<Clock::duration>(kOpenWait * (1 << doublings), kOpenWaitMax);
            want.openAfter = now + wait;
            if (want.opens == kOpenFree + 1)
                UE_LOGW("media_device_sync: '%ls' was opened %u times here and did not play the host's track -- asked "
                        "again less often", key.c_str(), static_cast<unsigned>(kOpenFree));
        }
        if (result == MD::Apply::NoSuchTrack && !want.warned) {
            want.warned = true;
            ++g_missing;
            UE_LOGI("media_device_sync: '%ls' plays a track this peer cannot open (not in its catalog, or Custom Content off) -- "
                    "silent here", key.c_str());
        }
        if (result == MD::Apply::Done) {
            want.warned = false;
            want.opens = 0;
            want.openAfter = {};
        }
    }
}

}  // namespace

void Install(coop::net::Session* session) { g_session.store(session, std::memory_order_release); }

void Tick() {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s || !s->running() || !s->connected()) return;
    const auto now = Clock::now();
    if (now < g_nextPoll) return;
    g_nextPoll = now + kPoll;
    std::vector<void*> radios;
    Collect(radios);
    if (s->role() == coop::net::Role::Host) {
        PollHost(*s, radios, now);
        ++g_polls;
    } else {
        PollClient(*s, radios, now);
    }
}

void* DeviceOf(const std::wstring& key) { return FindDevice(key); }

Counters Read() {
    Counters c;
    c.statesSent = g_published;
    c.sendsRefused = g_sendsRefused;
    c.polls = g_polls;
    c.taken = g_applied;
    c.pending = static_cast<uint32_t>(g_edit.size());
    c.editsSent = g_edits;
    c.editsRefused = g_editsRefused;
    c.watching = g_watching;
    c.lastTrack = g_lastTrack;
    for (const auto& w : g_want)
        if (w.second.have && !w.second.settled) ++c.unsettled;
    return c;
}

void OnState(int senderSlot, const coop::net::MediaDeviceStatePayload& p) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    const std::wstring key = coop::remote_prop::KeyToWString(p.key);
    if (s->role() == coop::net::Role::Client) {
        Want& want = g_want[key];
        want.state = Decode(p);
        want.at = Clock::now();
        want.have = true;
        want.settled = false;
        g_lastTrack = p.track;
        if (want.state.track != want.openedFor) {   // another track: its opens are its own
            want.openedFor = want.state.track;
            want.opens = 0;
            want.openAfter = {};
        }
        ++g_applied;
        return;
    }
    void* const actor = FindDevice(key);
    if (!actor || !MD::IsDevice(actor)) {
        UE_LOGI("media_device_sync: slot %d's edit of '%ls' names no radio or TV here -- dropped", senderSlot, key.c_str());
        return;
    }
    // The track first: one this host cannot open refuses the whole edit, so no client can pause or retune a device with a
    // hash the host does not have.
    if (!MD::HasTrack(actor, p.track)) {
        UE_LOGI("media_device_sync: slot %d's edit of '%ls' names track %llx, which this host cannot open -- refused, nothing written",
                senderSlot, key.c_str(), static_cast<unsigned long long>(p.track));
        return;
    }
    const MD::Apply result = MD::ApplyState(actor, Decode(p));
    if (result == MD::Apply::Waiting) g_edit[key] = {Decode(p), 0};
    else g_edit.erase(key);
    ++g_applied;
    UE_LOGI("media_device_sync: slot %d set '%ls' track=%llx playing=%u mode=%u (%hs)", senderSlot, key.c_str(),
            static_cast<unsigned long long>(p.track), p.playing, p.mode, result == MD::Apply::Waiting ? "opening" : "applied");
}

void QueueConnectBroadcastForSlot(int slot) {
    if (slot > 0 && slot < static_cast<int>(coop::net::kMaxPeers)) g_owed |= 1u << slot;
}

bool LastSent(const std::wstring& key, SentRecord& out) {
    const auto it = g_last.find(key);
    if (it == g_last.end()) return false;
    out = it->second;
    return true;
}

bool InBounds(const coop::net::MediaDeviceStatePayload& p) {
    constexpr int64_t kMaxTicks = 24ll * 3600 * 10000000;   // a day, in 100 ns
    constexpr int32_t kMaxChannel = 15;                     // the game's media channels are 0 to 15
    constexpr float kMaxPicture = 1000.f;
    const auto picture = [](float v) { return std::isfinite(v) && std::fabs(v) <= kMaxPicture; };
    return p.ticks >= 0 && p.ticks <= kMaxTicks && p.playing <= 1 && p.mode <= 3 && p.channel >= -1 && p.channel <= kMaxChannel &&
           picture(p.volume) && picture(p.brightness) && picture(p.squeezeX) && picture(p.squeezeY);
}

void OnDisconnect() {
    if (g_published || g_edits || g_applied || g_missing)
        UE_LOGI("media_device_sync: session end -- published=%u edits=%u applied=%u missing=%u", g_published, g_edits, g_applied,
                g_missing);
    g_sent.clear();
    g_last.clear();
    g_owed = 0;
    g_edit.clear();
    g_want.clear();
    g_nextPoll = {};
    g_published = g_edits = g_applied = g_missing = 0;
    g_sendsRefused = g_editsRefused = g_polls = g_watching = 0;
    g_lastTrack = 0;
}

}  // namespace coop::media_device_sync
