// coop/world/media_device_sync.cpp -- see coop/world/media_device_sync.h.

#include "coop/world/media_device_sync.h"

#include "coop/interactables/atv_sync.h"  // an ATV radio's ATV, by its key
#include "coop/interactables/interactable_sync.h"  // a security camera by the camera lane's key
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/intent_bucket.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/net/wire_key_util.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/player/roster_ledger.h"  // PerSlotState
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

#include "l10n/l10n.h"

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
constexpr float kHearCm = 1200.f;  // 12 m: a player this near a silent copy, or with its window open, is told why

std::atomic<coop::net::Session*> g_session{nullptr};
Clock::time_point g_nextPoll{};

// Below, `camera` is the key of the camera a TV's screen shows, empty for none, beside a state that keeps no actor.
// HOST: what went out last.
struct Sent {
    MD::State state;
    std::wstring camera;
    Clock::time_point at{};
    std::wstring stands;  // the camera sent, or the one of a client's edit taken since
};
std::unordered_map<std::wstring, Sent> g_sent;
// HOST: a client's edit whose track is still opening, and the polls it has waited. An edit that does not come to Done in
// kEditPolls (a link that never opens, a TV with no cord) is dropped: the host's own state stands, and its sender is owed it.
struct Edit {
    MD::State state;
    std::wstring camera;
    uint16_t polls = 0;
    int slot = 0;  // whose edit it is, owed the host's state if it does not stand; 0 once that client has left
};
constexpr uint16_t kEditPolls = 24;
std::unordered_map<std::wstring, Edit> g_edit;
// HOST: each client's pace of putting another camera on a screen. Every one makes the engine a new picture to draw into.
constexpr coop::net::IntentBudget kCameraBudget{8.0f, 4.0f};
coop::roster_ledger::PerSlotState<coop::net::IntentBucket> g_cameraPace;
// HOST: the last decision on each device, for LastSent (a joiner's one-off send is not in g_sent, which says what all were told).
std::unordered_map<std::wstring, SentRecord> g_last;
// HOST: the slots whose ready edge owes them every device, sent to them alone at the next poll.
uint32_t g_owed = 0;
static_assert(coop::net::kMaxPeers <= 32, "g_owed holds one bit per slot");
// HOST: the clients' edits not yet answered, by device, a bit per slot owed this host's state of it: `refused` for one that
// named a track this host cannot open, marked so on the wire, `plain` for one that did not stand.
struct Debt {
    uint32_t refused = 0;
    uint32_t plain = 0;
};
std::unordered_map<std::wstring, Debt> g_debts;

// CLIENT: the state this copy is moved to, and what the player's interface last read.
struct Want {
    MD::State state;
    std::wstring camera;      // the one this copy's screen is to show
    std::wstring hostCamera;  // the host's last word of it
    std::wstring editCamera;  // what this client's last edit asked, standing while its prediction does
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
    // This client's last edit sent, until a state of the host is marked as its refusal or shows its choice: only such an
    // edit can be refused, so a mark with none standing says nothing.
    bool editStands = false;
    MD::State asked;
    std::wstring askedCamera;
    uint32_t refusals = 0;    // the refusals of this client's edits of this device
    bool silentSaid = false;  // the silent line was said, and this copy has not played since
    bool silentContentOff = false;  // the reason it gave: this game's Custom Content rule, not a missing track
    MD::State seen;
    std::wstring seenCamera;
    bool seenAny = false;
};
std::unordered_map<std::wstring, Want> g_want;

// Both roles: what a TV's screen was last bound to here and what it showed then, by device, and the binds made.
struct Screen {
    std::wstring wanted;
    std::wstring shown;
    uint32_t binds = 0;
};
std::unordered_map<std::wstring, Screen> g_screens;

uint32_t g_published = 0, g_edits = 0, g_applied = 0, g_missing = 0;
uint32_t g_unaskedMarks = 0;  // CLIENT: states marked as a refusal with no edit of this client's standing
// What the media device drill reads (Counters): the rest of the lane's decisions, each counted where it is taken.
uint32_t g_sendsRefused = 0, g_editsRefused = 0, g_polls = 0, g_watching = 0, g_answered = 0, g_answersKept = 0;
uint64_t g_lastTrack = 0;

// [dev red] media_device_send_off (host): the host's state is never sent, so no copy follows it.
bool SendOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::media_device_send_off);
    return off;
}
// [dev red] media_device_answer_off (host): a refused edit is not answered, so the client's copy keeps its own.
bool AnswerOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::media_device_answer_off);
    return off;
}
// [dev red] media_device_silent_off (client): the line for a copy that cannot open the host's track is never said.
bool SilentOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::media_device_silent_off);
    return off;
}
// [dev red] media_device_old_track (client): a change on a silent copy asks for the copy's own old track.
bool OldTrackKept() {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::media_device_old_track);
    return on;
}
// [dev red] media_device_edit_off (client): what the player changed through the interface is never asked of the host.
bool EditOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::media_device_edit_off);
    return off;
}

// [dev red] tv_camera_off (host): the screen's camera is read and judged, and the state goes without it.
bool CameraOff() {
    static const bool off = coop::config::ResolveFlag(coop::config_registry::rows::tv_camera_off);
    return off;
}

// The key of the camera a read screen shows: empty for none, or for a camera the camera lane has no key for.
std::wstring CameraKeyOf(const MD::State& state) {
    return state.isSecurity && state.camera ? coop::interactable_sync::CameraKey(state.camera) : std::wstring();
}

// MD::Read, with the screen's camera as its key: the actor read is not kept.
bool ReadKeyed(void* actor, MD::State& state, std::wstring& camera) {
    if (!MD::Read(actor, state)) return false;
    camera = CameraKeyOf(state);
    state.camera = nullptr;
    return true;
}

// The screen of `actor` to the camera `camera` names, empty for none; its actor is resolved now and never kept. Neither of
// the game's calls bears repeating, so none is made for a screen that shows that camera, or that has not changed since it
// was bound to it: with two cameras of one name the game binds the first of its list. A key that names no camera here
// leaves the screen as it is, for the next poll.
void MoveScreen(const std::wstring& device, void* actor, const std::wstring& camera) {
    MD::State screen;
    if (!MD::ReadScreen(actor, screen)) return;
    MD::State wanted;
    wanted.isSecurity = !camera.empty();
    if (wanted.isSecurity) {
        const std::wstring shown = CameraKeyOf(screen);
        if (shown == camera) return;
        const auto last = g_screens.find(device);
        if (last != g_screens.end() && last->second.wanted == camera && last->second.shown == shown) return;
        wanted.camera = coop::interactable_sync::ResolveCamera(camera);
        if (!wanted.camera) return;
    }
    if (!MD::ApplyScreen(actor, wanted) || !wanted.isSecurity) return;
    MD::ReadScreen(actor, screen);
    Screen& bound = g_screens[device];
    bound.wanted = camera;
    bound.shown = CameraKeyOf(screen);
    ++bound.binds;
    if (bound.shown != camera)
        UE_LOGI("media_device_sync: '%ls' was bound by the name of camera '%ls' and shows another of that name, or none -- "
                "left so", device.c_str(), camera.c_str());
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

coop::net::MediaDeviceStatePayload Encode(const std::wstring& key, const MD::State& state, const std::wstring& camera) {
    coop::net::MediaDeviceStatePayload p{};
    for (size_t i = 0; i < key.size() && i < sizeof(p.key.data); ++i)
        p.key.data[p.key.len++] = static_cast<char>(key[i]);  // save keys are ASCII
    coop::net::WireKeyFromString(camera, p.camera);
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

// What the host sends a client: the state and its screen's camera.
coop::net::MediaDeviceStatePayload HostPayload(const std::wstring& key, const MD::State& state, const std::wstring& camera) {
    const bool held = !camera.empty() && CameraOff();
    if (held)
        UE_LOGW("media_device_sync: [dev red] tv_camera_off -- '%ls' shows camera '%ls', sent without it", key.c_str(), camera.c_str());
    return Encode(key, state, held ? std::wstring() : camera);
}

// The screen is compared by its camera's key, which is all the wire says of it.
bool SameChoice(const MD::State& a, const std::wstring& aCamera, const MD::State& b, const std::wstring& bCamera) {
    return a.track == b.track && a.playing == b.playing && a.mode == b.mode && a.channel == b.channel &&
           a.volume == b.volume && a.brightness == b.brightness && a.squeezeX == b.squeezeX && a.squeezeY == b.squeezeY &&
           aCamera == bCamera;
}

void Note(const std::wstring& key, const MD::State& state, const std::wstring& camera, bool keptBack) {
    g_last[key] = {state, g_published + g_sendsRefused, keptBack, camera};
}

// This device's state to the slots of `slots` alone, which no one else needs again: a joiner's ready edge or an edit that
// did not stand, or, marked so on the wire (`refused`), the answer to a refused edit. Returns the slots whose send did not
// go out.
uint32_t SendOwed(coop::net::Session& s, const std::wstring& key, const MD::State& state, const std::wstring& camera,
                  uint32_t slots, bool refused) {
    if (!slots) return 0;
    coop::net::MediaDeviceStatePayload p = HostPayload(key, state, camera);
    p.refused = refused ? 1 : 0;
    const char* const why = refused ? "refused edit" : "owed state";
    uint32_t unsent = 0;
    for (int slot = 1; slot < static_cast<int>(coop::net::kMaxPeers); ++slot) {
        if (!(slots & (1u << slot))) continue;
        if (SendOff()) {
            UE_LOGW("media_device_sync: [dev red] media_device_send_off -- '%ls' is NOT sent to slot %d's %s", key.c_str(), slot, why);
            ++g_sendsRefused;
            if (refused) ++g_answersKept;
            Note(key, state, camera, true);
        } else if (refused && AnswerOff()) {
            UE_LOGW("media_device_sync: [dev red] media_device_answer_off -- slot %d's refused edit of '%ls' is NOT answered", slot,
                    key.c_str());
            ++g_answersKept;
        } else if (s.SendReliableToSlot(slot, coop::net::ReliableKind::MediaDeviceState, &p, sizeof(p))) {
            ++g_published;
            if (refused) {
                ++g_answered;
                UE_LOGI("media_device_sync: '%ls' track=%llx playing=%d sent to slot %d as the answer to its refused edit", key.c_str(),
                        static_cast<unsigned long long>(state.track), state.playing ? 1 : 0, slot);
            }
            Note(key, state, camera, false);
        } else {
            unsent |= 1u << slot;
        }
    }
    return unsent;
}

// HOST: slot `slot` is owed this host's own state of the device; `refused`, as the answer to its refused edit.
void Owe(const std::wstring& key, int slot, bool refused) {
    if (slot <= 0 || slot >= static_cast<int>(coop::net::kMaxPeers)) return;
    Debt& debt = g_debts[key];
    (refused ? debt.refused : debt.plain) |= 1u << slot;
}

// HOST: slot `slot`'s edit moves the screen only where its camera is not the one that stands: a change of the volume then
// puts out no camera that has no key, nor brings back an earlier one, and a pick back before the next send counts. A
// screen that cannot show what was asked is owed to the sender as this host has it.
void MoveForEdit(const std::wstring& key, void* actor, const std::wstring& camera, int slot) {
    const auto sent = g_sent.find(key);
    if (sent != g_sent.end() && sent->second.stands == camera) return;
    MoveScreen(key, actor, camera);
    MD::State screen;
    if (!MD::ReadScreen(actor, screen)) return;
    if (screen.isSecurity == camera.empty() || CameraKeyOf(screen) != camera) Owe(key, slot, false);
    else if (sent != g_sent.end()) sent->second.stands = camera;
}

void PollHost(coop::net::Session& s, const std::vector<void*>& radios, Clock::time_point now) {
    for (void* actor : radios) {
        const std::wstring key = KeyOf(actor);
        if (key.empty()) continue;
        // A client's edit that met a track still opening waits here, and what this copy reads until then is not the state.
        const auto edit = g_edit.find(key);
        if (edit != g_edit.end()) {
            MoveForEdit(key, actor, edit->second.camera, 0);  // its sender was owed at its arrival
            if (MD::ApplyState(actor, edit->second.state) == MD::Apply::Waiting) {
                if (++edit->second.polls < kEditPolls) continue;
                UE_LOGW("media_device_sync: a client's edit of '%ls' did not come to its state in %u polls (the track did not open, "
                        "or a TV has no cord) -- dropped, this host's own state stands", key.c_str(), static_cast<unsigned>(kEditPolls));
                Owe(key, edit->second.slot, false);
            }
            g_edit.erase(edit);
        }
        MD::State state;
        std::wstring camera;
        const bool readable = ReadKeyed(actor, state, camera);
        auto it = g_sent.find(key);
        // A bound camera with no key goes out as the last one sent: an empty key would put every copy's screen out.
        if (state.isSecurity && camera.empty() && it != g_sent.end()) camera = it->second.camera;
        // What a slot owed this device is told: an unreadable device (its track opening) is sent as it last was, and the change
        // reaches all when it settles. One never sent keeps a client's debt until it reads.
        if (const MD::State* const told = readable ? &state : it != g_sent.end() ? &it->second.state : nullptr) {
            const std::wstring& shown = readable ? camera : it->second.camera;
            if (g_owed) SendOwed(s, key, *told, shown, g_owed, false);
            if (const auto debt = g_debts.find(key); debt != g_debts.end()) {
                Debt& owed = debt->second;
                owed.plain = SendOwed(s, key, *told, shown, owed.plain, false);
                owed.refused = SendOwed(s, key, *told, shown, owed.refused, true);
                if (!owed.plain && !owed.refused) g_debts.erase(debt);
            }
        }
        if (!readable) continue;
        const bool changed = it == g_sent.end() || !SameChoice(it->second.state, it->second.camera, state, camera);
        if (!changed && (!state.playing || now - it->second.at < kHeartbeat)) continue;
        if (SendOff()) {
            UE_LOGW("media_device_sync: [dev red] media_device_send_off -- '%ls' track=%llx is NOT sent", key.c_str(),
                    static_cast<unsigned long long>(state.track));
            g_sent[key] = {state, camera, now, camera};
            ++g_sendsRefused;
            Note(key, state, camera, true);
            continue;
        }
        const coop::net::MediaDeviceStatePayload p = HostPayload(key, state, camera);
        if (!s.SendReliable(coop::net::ReliableKind::MediaDeviceState, &p, sizeof(p))) continue;
        g_sent[key] = {state, camera, now, camera};
        ++g_published;
        Note(key, state, camera, false);
        if (changed)
            UE_LOGI("media_device_sync: '%ls' track=%llx playing=%d mode=%u camera='%ls' -- MediaDeviceState sent (#%u)", key.c_str(),
                    static_cast<unsigned long long>(state.track), state.playing ? 1 : 0, state.mode, camera.c_str(), g_published);
    }
    g_owed = 0;
}

bool NearLocalPlayer(void* actor) {
    void* const local = coop::players::Registry::Get().Local();
    ue_wrap::FVector me{}, at{};
    if (!local || !ue_wrap::engine::TryGetActorLocation(local, me) || !ue_wrap::engine::TryGetActorLocation(actor, at)) return false;
    const float x = me.X - at.X, y = me.Y - at.Y, z = me.Z - at.Z;
    return x * x + y * y + z * z <= kHearCm * kHearCm;
}

// CLIENT: a copy silent because this peer cannot open the track the host plays says why to a player who is there to miss
// it, with the device's window open or within kHearCm of its own place: once while the copy stays silent, whatever the host
// plays next, and again when the reason changes.
void TellSilent(void* actor, bool windowOpen, Want& want) {
    const bool contentOff = !MD::CustomContentOn(actor);
    if (contentOff != want.silentContentOff) {
        want.silentContentOff = contentOff;
        want.silentSaid = false;
    }
    if (want.silentSaid || (!windowOpen && !NearLocalPlayer(actor))) return;
    if (SilentOff()) {
        static bool noted = false;
        if (!noted) UE_LOGW("media_device_sync: [dev red] media_device_silent_off -- the silent copy's line is never said");
        noted = true;
        return;
    }
    want.silentSaid = true;
    coop::hint_feed::Say(SilentLine(contentOff), coop::hint_feed::Kind::Notice);
}

// The state `want` holds, as it stands at `now`: the track's time runs on while it plays.
MD::State CarriedTo(const Want& want, Clock::time_point now) {
    MD::State state = want.state;
    if (state.playing) state.ticks += std::chrono::duration_cast<std::chrono::microseconds>(now - want.at).count() * 10;
    return state;
}

// CLIENT: what the player's change asks of the host. A copy that cannot open the host's track still names its own old one,
// so where the player picked nothing (the reading does not play and names the track the last one named) the track, play
// state and time asked are the host's. A TV's channel is no pick: it is the screen its track plays on.
MD::State AskedEdit(const Want& want, const MD::State& read, Clock::time_point now) {
    const bool picked = read.playing || read.track != want.seen.track;
    if (!want.have || !want.warned || picked) return read;
    if (OldTrackKept()) {
        UE_LOGW("media_device_sync: [dev red] media_device_old_track -- the silent copy's change asks for its own old track");
        return read;
    }
    const MD::State host = CarriedTo(want, now);
    MD::State edit = read;
    edit.track = host.track;
    edit.playing = host.playing;
    edit.ticks = host.ticks;
    return edit;
}

// CLIENT: the camera an edit asks for. The player's pick where this change is of the screen and the camera picked has a
// key; else this client's last edit's while its prediction stands, and the host's past that.
std::wstring AskedCamera(const Want& want, const MD::State& read, const std::wstring& camera, Clock::time_point now) {
    if (camera != want.seenCamera) return read.isSecurity && camera.empty() ? want.hostCamera : camera;
    return now < want.predictUntil ? want.editCamera : want.hostCamera;
}

// CLIENT: the player's change, asked of the host and predicted here: `edit` is its body, `asked` its camera, and
// `camera` what the screen here shows.
void SendEdit(coop::net::Session& s, const std::wstring& key, Want& want, const MD::State& edit, const std::wstring& asked,
              const std::wstring& camera, Clock::time_point now) {
    if (camera != want.seenCamera) {  // the player's own bind: this copy has it, so none is made for it
        Screen& own = g_screens[key];
        own.wanted = own.shown = camera;
    }
    const coop::net::MediaDeviceStatePayload p = Encode(key, edit, asked);
    if (EditOff()) {
        UE_LOGW("media_device_sync: [dev red] media_device_edit_off -- '%ls' track=%llx is NOT asked of the host",
                key.c_str(), static_cast<unsigned long long>(edit.track));
        ++g_editsRefused;
    } else if (s.SendReliableToSlot(0, coop::net::ReliableKind::MediaDeviceState, &p, sizeof(p))) {
        ++g_edits;
        want.editStands = true;
        want.asked = edit;
        want.askedCamera = asked;
    }
    want.state = edit;
    want.camera = want.editCamera = asked;
    want.at = now;
    want.have = true;
    want.settled = false;
    want.predictUntil = now + kPredictFor;
    UE_LOGI("media_device_sync: '%ls' changed here, track=%llx playing=%d mode=%u camera='%ls' -- MediaDeviceState sent (#%u)",
            key.c_str(), static_cast<unsigned long long>(edit.track), edit.playing ? 1 : 0, edit.mode, asked.c_str(), g_edits);
}

void PollClient(coop::net::Session& s, const std::vector<void*>& radios, Clock::time_point now) {
    void* const open = MD::DeviceWithOpenInterface(coop::players::Registry::Get().Local());
    for (void* actor : radios) {
        const std::wstring key = KeyOf(actor);
        if (key.empty()) continue;
        Want& want = g_want[key];
        MD::State read;
        std::wstring camera;
        const bool readable = ReadKeyed(actor, read, camera);
        if (actor != open) {
            want.seenAny = false;
            want.laneMoved = false;
        } else if (readable) {  // while a track opens only the screen reads, and the last reading stands
            // What this lane itself moved the copy to is not the player's edit: the reading after its own apply is adopted.
            if (want.laneMoved) {
                want.laneMoved = false;
            } else if (want.seenAny && !SameChoice(want.seen, want.seenCamera, read, camera)) {
                SendEdit(s, key, want, AskedEdit(want, read, now), AskedCamera(want, read, camera, now), camera, now);
            }
            want.seen = read;
            want.seenCamera = camera;
            if (!want.seenAny) ++g_watching;
            want.seenAny = true;
        } else if (MD::State screen; want.seenAny && want.have && MD::ReadScreen(actor, screen) &&
                                     CameraKeyOf(screen) != want.seenCamera) {
            // With a track opening, a change of the screen is still the player's pick; the rest of its edit is what this
            // copy holds.
            const std::wstring picked = CameraKeyOf(screen);
            SendEdit(s, key, want, CarriedTo(want, now), AskedCamera(want, screen, picked, now), picked, now);
            want.seenCamera = picked;
        }
        if (!want.have || now < want.predictUntil) continue;
        MoveScreen(key, actor, want.camera);  // before the wait below, which is a track's
        if (actor == open) {  // the screen reads whatever the track does, and this move is not the player's edit either
            MD::State screen;
            if (MD::ReadScreen(actor, screen)) want.seenCamera = CameraKeyOf(screen);
        }
        const MD::State target = CarriedTo(want, now);
        if (now < want.openAfter) continue;
        bool opened = false;
        const MD::Apply result = MD::ApplyState(actor, target, &opened);
        want.settled = result != MD::Apply::Waiting;
        if (result == MD::Apply::Done && !target.track) MD::ClearTrack(actor);  // the host's device has none
        if (actor == open) {   // the copy this lane just moved: what it reads now is its own, and never the player's edit
            MD::State after;
            std::wstring shows;
            if (ReadKeyed(actor, after, shows)) want.seen = after;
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
        if (result == MD::Apply::NoSuchTrack && target.playing) TellSilent(actor, actor == open, want);
        if (result == MD::Apply::Done) {
            if (target.playing) want.silentSaid = false;
            want.warned = false;
            want.opens = 0;
            want.openAfter = {};
        }
    }
}

}  // namespace

const char* RefusalLine() { return l10n::T("The host does not have that track."); }

const char* SilentLine(bool contentOff) {
    return contentOff ? l10n::T("The host plays a custom track. Custom Content is off in your game.")
                      : l10n::T("The host plays a track you do not have.");
}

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
    c.answersSent = g_answered;
    c.answersKept = g_answersKept;
    return c;
}

bool HeldFor(const std::wstring& key, Held& out) {
    const auto it = g_want.find(key);
    if (it == g_want.end() || !it->second.have) return false;
    const Want& want = it->second;
    out.state = want.state;
    out.settled = want.settled;
    out.refusals = want.refusals;
    out.silentSaid = want.silentSaid;
    out.camera = want.camera;
    const auto screen = g_screens.find(key);
    out.binds = screen != g_screens.end() ? screen->second.binds : 0;
    return true;
}

void OnState(int senderSlot, const coop::net::MediaDeviceStatePayload& p) {
    auto* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    const std::wstring key = coop::remote_prop::KeyToWString(p.key);
    if (s->role() == coop::net::Role::Client) {
        Want& want = g_want[key];
        want.state = Decode(p);
        want.camera = want.hostCamera = coop::net::StringFromWireKey(p.camera);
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
        if (want.editStands && (p.refused || SameChoice(want.state, want.camera, want.asked, want.askedCamera))) {
            want.editStands = false;
            if (p.refused) {
                want.predictUntil = {};  // the host's answer to this client's own edit: the host's state stands at once
                ++want.refusals;
                coop::hint_feed::Say(RefusalLine(), coop::hint_feed::Kind::Refusal);
            }
        } else if (p.refused) {
            ++g_unaskedMarks;
        }
        return;
    }
    if (p.refused) {
        UE_LOGW("media_device_sync: slot %d's message of '%ls' carries the mark of a host's refusal -- dropped", senderSlot, key.c_str());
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
        Owe(key, senderSlot, true);
        return;
    }
    const std::wstring camera = coop::net::StringFromWireKey(p.camera);
    const auto sent = g_sent.find(key);
    if (!camera.empty() && (sent == g_sent.end() || sent->second.stands != camera) &&
        !g_cameraPace[senderSlot].Take(kCameraBudget, coop::net::NowMs())) {
        Owe(key, senderSlot, false);  // nothing written: the sender comes back to what the host shows
        return;
    }
    MoveForEdit(key, actor, camera, senderSlot);
    const MD::Apply result = MD::ApplyState(actor, Decode(p));
    // Another client's edit still waiting gives way to this one: its sender is owed what the host comes to.
    if (const auto waiting = g_edit.find(key); waiting != g_edit.end() && waiting->second.slot != senderSlot)
        Owe(key, waiting->second.slot, false);
    if (result == MD::Apply::Waiting) g_edit[key] = {Decode(p), camera, 0, senderSlot};
    else g_edit.erase(key);
    ++g_applied;
    UE_LOGI("media_device_sync: slot %d set '%ls' track=%llx playing=%u mode=%u camera='%ls' (%hs)", senderSlot, key.c_str(),
            static_cast<unsigned long long>(p.track), p.playing, p.mode, camera.c_str(),
            result == MD::Apply::Waiting ? "opening" : "applied");
}

void QueueConnectBroadcastForSlot(int slot) {
    if (slot > 0 && slot < static_cast<int>(coop::net::kMaxPeers)) g_owed |= 1u << slot;
}

void OnPeerLeft(int slot) {
    if (slot <= 0 || slot >= static_cast<int>(coop::net::kMaxPeers)) return;
    for (auto it = g_debts.begin(); it != g_debts.end();) {
        it->second.refused &= ~(1u << slot);
        it->second.plain &= ~(1u << slot);
        it = it->second.refused || it->second.plain ? std::next(it) : g_debts.erase(it);
    }
    for (auto& edit : g_edit)
        if (edit.second.slot == slot) edit.second.slot = 0;  // the edit still comes to its state; no one is left to answer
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
    return p.ticks >= 0 && p.ticks <= kMaxTicks && p.playing <= 1 && p.mode <= 3 && p.refused <= 1 && p.channel >= -1 &&
           p.channel <= kMaxChannel && picture(p.volume) && picture(p.brightness) && picture(p.squeezeX) && picture(p.squeezeY) &&
           p.camera.len <= sizeof(p.camera.data);
}

void OnDisconnect() {
    if (g_published || g_edits || g_applied || g_missing)
        UE_LOGI("media_device_sync: session end -- published=%u edits=%u applied=%u missing=%u unasked_refusals=%u", g_published,
                g_edits, g_applied, g_missing, g_unaskedMarks);
    g_sent.clear();
    g_last.clear();
    g_owed = 0;
    g_debts.clear();
    g_edit.clear();
    g_want.clear();
    g_screens.clear();
    g_nextPoll = {};
    g_published = g_edits = g_applied = g_missing = g_unaskedMarks = 0;
    g_sendsRefused = g_editsRefused = g_polls = g_watching = g_answered = g_answersKept = 0;
    g_lastTrack = 0;
}

}  // namespace coop::media_device_sync
