// coop/interactables/laptop_camera_words.cpp -- see laptop_camera_words.h.

#include "laptop_camera_words.h"  // co-located private header (src tree, not include/)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"  // the drill's reds
#include "coop/element/object_scan_hub.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/net/refusal_tally.h"
#include "coop/net/wire_key_util.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/devices/laptop_widget.h"
#include "ue_wrap/devices/security_camera.h"

#include <cstring>
#include <utility>

namespace coop::laptop_camera::words {
namespace {

namespace SC = ue_wrap::security_camera;
namespace IS = coop::interactable_sync;

// The camera every indexed camera's `spec` follows, once known.
bool                  g_litKnown = false;
ue_wrap::CachedObjRef g_litCam;
std::wstring          g_litKey;

// The aim this peer last saw its laptop's camera told, and that camera.
ue_wrap::CachedObjRef g_aimCam;
Aim  g_aim;
bool g_applying = false;

ue_wrap::CachedObjRef g_keyAsked;  // the camera a full pass was last asked for

coop::net::RefusalTally g_refusals{"laptop_camera"};

bool SameSubject(const Payload& a, const Payload& b) {
    return a.what == b.what && (a.what == wire::kWhatLit || std::memcmp(&a.key, &b.key, sizeof(a.key)) == 0);
}

// What the older word changes and the newer one of the same subject does not. A lit word's change is its key.
void Join(Payload& newer, const Payload& older) {
    if (newer.what == wire::kWhatLit) {
        if (older.changed && !newer.changed) newer.key = older.key;
    } else {
        if ((older.changed & wire::kChangedAim) && !(newer.changed & wire::kChangedAim)) {
            newer.rotX = older.rotX;
            newer.rotY = older.rotY;
            newer.zoom = older.zoom;
        }
        if ((older.changed & wire::kChangedName) && !(newer.changed & wire::kChangedName)) {
            newer.nameLen = older.nameLen;
            std::memcpy(newer.name, older.name, sizeof(newer.name));
        }
    }
    newer.changed |= older.changed;
}

}  // namespace

std::wstring NameOf(const Payload& word) {
    const int n = word.nameLen < wire::kNameUnits ? word.nameLen : wire::kNameUnits;
    return std::wstring(word.name, word.name + n);
}

Payload LitWord(const std::wstring& key) {
    Payload p{};
    p.what = wire::kWhatLit;
    coop::net::WireKeyFromString(key, p.key);
    return p;
}

Payload CameraSubject(const std::wstring& key, uint8_t changed) {
    Payload p{};
    p.what = wire::kWhatCamera;
    p.changed = changed;
    coop::net::WireKeyFromString(key, p.key);
    return p;
}

bool CameraWord(const std::wstring& key, void* cam, Payload& word) {
    word = CameraSubject(key, 0);
    Aim a;
    std::wstring name;
    if (!ReadAim(cam, a) || !SC::ReadName(cam, name)) return false;
    word.rotX = a.x;
    word.rotY = a.y;
    word.zoom = a.zoom;
    word.nameLen = static_cast<uint8_t>(name.size() < wire::kNameUnits ? name.size() : wire::kNameUnits);
    for (int i = 0; i < word.nameLen; ++i) word.name[i] = static_cast<char16_t>(name[i]);
    return true;
}

bool WordQueue::Push(const Payload& newer) {
    for (Queued& q : items_) {
        if (!SameSubject(q.word, newer)) continue;
        Payload joined = newer;
        Join(joined, q.word);
        // A lit entry that names another camera waits for that one, from now.
        if (std::memcmp(&joined.key, &q.word.key, sizeof(joined.key)) != 0) {
            q.key = coop::net::StringFromWireKey(joined.key);
            q.queuedAt = IS::CameraIndexPasses();
        }
        q.word = joined;
        return true;
    }
    if (items_.size() >= kMax) return false;
    items_.push_back(Queued{newer, coop::net::StringFromWireKey(newer.key), IS::CameraIndexPasses()});
    return true;
}

void WordQueue::Strip(const Payload& subject, uint8_t bits) {
    for (Queued& q : items_)
        if (SameSubject(q.word, subject)) q.word.changed &= static_cast<uint8_t>(~bits);
}

bool WordQueue::HasLit() const {
    for (const Queued& q : items_)
        if (q.word.what == wire::kWhatLit) return true;
    return false;
}

bool WordQueue::HasCamera(const std::wstring& key) const {
    for (const Queued& q : items_)
        if (q.word.what == wire::kWhatCamera && q.key == key) return true;
    return false;
}

const std::wstring& LitKey() { return g_litKey; }
void* LitActor() { return g_litCam.Get(); }

void PickLit(void* cam, const std::wstring& key) {
    g_litKnown = true;
    g_litCam.Set(cam);
    g_litKey = key;
}

void TakeLit(const std::wstring& key) {
    void* const cam = IS::ResolveCamera(key);
    void* const was = g_litCam.Get();
    if (was != cam) SetSpec(was, false);  // one with no key is in no index, so no sweep puts it out
    PickLit(cam, key);
}

bool LitMoved(std::wstring& key) {
    void* cam = g_litCam.Get();
    if (!cam) return false;
    key = IS::CameraKey(cam);
    return !key.empty() && key != g_litKey;
}

void RekeyLit(const std::wstring& key) { g_litKey = key; }

void ForgetLit() {
    g_litKnown = false;
    g_litCam.Reset();
    g_litKey.clear();
}

void SetSpec(void* cam, bool on) {
    bool cur = false;
    if (cam && SC::ReadSpec(cam, cur) && cur != on && SC::WriteSpec(cam, on)) SC::CallUpd(cam);
}

void Sweep() {
    if (!g_litKnown) return;
    std::vector<std::pair<std::wstring, void*>> cams;
    IS::LiveCameras(cams);
    void* const lit = g_litCam.Get();
    for (const auto& c : cams) {
        const bool on = lit ? c.second == lit : !g_litKey.empty() && c.first == g_litKey;
        if (on && !lit) g_litCam.Set(c.second);
        SetSpec(c.second, on);
    }
}

bool ReadAim(void* cam, Aim& aim) { return SC::ReadAim(cam, aim.x, aim.y, aim.zoom); }

// By the game's own verb, which clamps and turns smoothly. The sliders take the values too: the next drag sends all
// three.
void ApplyAim(void* cam, const Payload& word) {
    Aim own;
    if (!ReadAim(cam, own)) return;
    if (own == Aim{word.rotX, word.rotY, word.zoom}) return;
    g_applying = true;
    SC::CallAddAngle(cam, word.rotX - own.x, word.rotY - own.y, word.zoom - own.zoom);
    g_applying = false;
    Aim now;
    if (!ReadAim(cam, now)) return;
    if (g_aimCam.Is(cam)) g_aim = now;
    void* widget = ue_wrap::laptop_widget::Widget();
    if (widget && SC::LaptopCamOf(widget) == cam) SC::SetLaptopAimSliders(widget, now.x, now.y, now.zoom);
}

// The slot's name box too: a stale one writes the old name back when it loses the focus.
void ApplyName(void* cam, const Payload& word) {
    const std::wstring wanted = NameOf(word);
    std::wstring own;
    if (!SC::ReadName(cam, own) || own == wanted || !SC::WriteName(cam, wanted)) return;
    if (void* widget = ue_wrap::laptop_widget::Widget()) SC::SetLaptopSlotNames(widget, cam, wanted);
}

bool Applying() { return g_applying; }

bool AimTold(void* cam, const Aim& now) { return g_aimCam.Is(cam) && now == g_aim; }

void TellAim(void* cam, const Aim& now) {
    g_aimCam.Set(cam);
    g_aim = now;
}

void SeeAim(void* cam) {
    g_aimCam.Reset();
    if (ReadAim(cam, g_aim)) g_aimCam.Set(cam);
}

void AskForKey(void* cam) {
    if (g_keyAsked.Is(cam)) return;
    g_keyAsked.Set(cam);
    coop::element::scan_hub::RequestFullPass();
}

void ForgetCameras() {
    g_aimCam.Reset();
    g_keyAsked.Reset();
}

bool LightOff() {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::camera_light_off);
    return s_off;
}

bool JoinOff() {
    static const bool s_off = coop::config::ResolveFlag(coop::config_registry::rows::camera_join_off);
    return s_off;
}

bool Held(uint8_t changed) {
    static const bool s_aimOff = coop::config::ResolveFlag(coop::config_registry::rows::camera_aim_off);
    static const bool s_nameOff = coop::config::ResolveFlag(coop::config_registry::rows::camera_name_off);
    return ((changed & wire::kChangedAim) != 0 && s_aimOff) || ((changed & wire::kChangedName) != 0 && s_nameOff);
}

void Refuse(uint8_t sender, const char* why) {
    g_refusals.Note(sender, why, coop::net::RefusalTally::Clock::now());
}

void FlushRefusals() { g_refusals.Flush(coop::net::RefusalTally::Clock::now()); }
void ClearRefusals() { g_refusals.Clear(); }

}  // namespace coop::laptop_camera::words
