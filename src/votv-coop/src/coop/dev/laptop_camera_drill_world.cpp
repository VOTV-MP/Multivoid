// coop/dev/laptop_camera_drill_world.cpp -- see coop/dev/laptop_camera_drill.h. What a peer reads of the cameras, and
// the calls the drill makes on the laptop, the TV and the kerfur.

#include "laptop_camera_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/director/routes.h"  // ReachableStandpoints
#include "coop/dev/drill_marker.h"
#include "coop/dev/spawn_npc.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/interactables/interactable_sync.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/desk/device_screen.h"
#include "ue_wrap/devices/appliance.h"
#include "ue_wrap/devices/laptop.h"
#include "ue_wrap/devices/security_camera.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/world/media_device.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iterator>

namespace coop::dev::laptop_camera_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace SC = ue_wrap::security_camera;
namespace IS = coop::interactable_sync;
namespace DO = coop::device_occupancy;
namespace MD = ue_wrap::media_device;
namespace D  = coop::director;
namespace DM = coop::dev::drill_marker;

constexpr const wchar_t* kClaim = L"laptop";
constexpr uint8_t kEnterAction = 4;  // the laptop's and the TV's interface
constexpr float kRingCm = 60.f, kReachCm = 60.f;
constexpr int kStandpoints = 6, kWalkDeadlineS = 400;

// FNV-1a over the bytes, folded to the sixteen bits a marker carries.
constexpr uint32_t kSeed = 2166136261u;
uint32_t Mix(uint32_t h, const void* data, size_t n) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
    return h;
}
uint32_t Text(uint32_t h, const std::wstring& s) { return Mix(h, s.c_str(), (s.size() + 1) * sizeof(wchar_t)); }
uint16_t Fold(uint32_t h) { return static_cast<uint16_t>((h >> 16) ^ h); }

void* MemberObject(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return nullptr;
    void* const held = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(obj) + off);
    return (held && R::IsLive(held)) ? held : nullptr;
}

bool MemberFlag(void* obj, const wchar_t* name, bool& out) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return false;
    out = *reinterpret_cast<bool*>(reinterpret_cast<uint8_t*>(obj) + off);
    return true;
}

// The laptop's Box holds the player: the volume a use of its screen is judged against.
bool InBox(void* box, void* me) {
    void* const fn = R::FindDispatchFunctionCached(R::ClassOf(box), L"IsOverlappingActor");
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    if (!f.valid()) return false;
    f.Set<void*>(L"Other", me);
    return ue_wrap::Call(box, f) && f.Get<bool>(L"ReturnValue");
}

void* BaseLaptop() {
    ue_wrap::laptop::EnsureResolved();
    return ue_wrap::laptop::Instance();
}

ue_wrap::FVector Beside(float dx, float dy) {
    void* const laptop = BaseLaptop();
    ue_wrap::FVector at{};
    if (laptop) E::TryGetActorLocation(laptop, at);
    return {at.X + dx, at.Y + dy, at.Z + 30.f};
}

// ---- the TV search ----
struct TvFind { uint16_t hash; void* tv; };
void FindTv(void* ctx, void* obj, int32_t) {
    auto* f = static_cast<TvFind*>(ctx);
    if (f->tv || R::NameStartsWith(R::NameOf(obj), L"Default__") || !R::IsLive(obj)) return;
    const std::wstring key = ue_wrap::prop::GetInteractableKeyString(obj);
    if (!key.empty() && KeyHash(key) == f->hash) f->tv = obj;
}

// A camera's angles and zoom, to half a unit.
void HalfUnits(void* cam, int32_t (&out)[3]) {
    float x = 0, y = 0, zoom = 0;
    SC::ReadAim(cam, x, y, zoom);
    out[0] = static_cast<int32_t>(std::lround(x * 2));
    out[1] = static_cast<int32_t>(std::lround(y * 2));
    out[2] = static_cast<int32_t>(std::lround(zoom * 2));
}

}  // namespace

uint32_t Token(Word word, int senderSlot, uint32_t value) {
    return (static_cast<uint32_t>(word) << 24) | ((static_cast<uint32_t>(senderSlot) & 0xFFu) << 16) | (value & 0xFFFFu);
}

void Say(coop::net::Session& s, Word word, uint32_t value) {
    const int me = s.role() == coop::net::Role::Host ? 0
                       : static_cast<int>(coop::players::Registry::Get().LocalPeerId());
    DM::Send(s, DM::Tag::kCamera, Token(word, me, value));
}

void SayTo(coop::net::Session& s, int slot, Word word, uint32_t value) {
    DM::SendToSlot(s, slot, DM::Tag::kCamera, Token(word, 0, value));
}

Cameras Indexed() {
    Cameras cams;
    IS::LiveCameras(cams);
    std::sort(cams.begin(), cams.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return cams;
}

uint16_t KeyHash(const std::wstring& key) { return Fold(Text(kSeed, key)); }

void* CameraOfHash(uint16_t hash) {
    for (const auto& c : Indexed())
        if (KeyHash(c.first) == hash) return c.second;
    return nullptr;
}

bool Lit(void* cam) {
    bool on = false;
    return SC::ReadSpec(cam, on) && on;
}

bool LitAlone(void* cam) {
    if (!cam || !Lit(cam)) return false;
    for (const auto& c : Indexed())
        if (c.second != cam && Lit(c.second)) return false;
    return true;
}

bool LampOn(void* cam) {
    bool on = false;
    return SC::ReadLight(cam, on) && on;
}

std::wstring NameOf(void* cam) {
    std::wstring name;
    SC::ReadName(cam, name);
    return name;
}

uint16_t LightDigest() {
    uint32_t h = kSeed;
    for (const auto& c : Indexed())
        if (Lit(c.second)) h = Text(h, c.first);
    return Fold(h);
}

uint16_t AimDigest() {
    uint32_t h = kSeed;
    for (const auto& c : Indexed()) {
        int32_t v[3];
        HalfUnits(c.second, v);
        h = Mix(Text(h, c.first), v, sizeof(v));
    }
    return Fold(h);
}

uint16_t NameDigest() {
    uint32_t h = kSeed;
    for (const auto& c : Indexed()) h = Text(Text(h, c.first), NameOf(c.second));
    return Fold(h);
}

void LogCameras(const char* when) {
    for (const auto& c : Indexed()) {
        float x = 0, y = 0, zoom = 0;
        bool active = false;
        SC::ReadAim(c.second, x, y, zoom);
        SC::ReadActive(c.second, active);
        UE_LOGI("[LAPTOP-CAMERA-DRILL] %s: camera '%ls' spec %d aim %.1f/%.1f/%.1f name '%ls' active %d lamp %d", when,
                c.first.c_str(), Lit(c.second) ? 1 : 0, x, y, zoom, NameOf(c.second).c_str(), active ? 1 : 0,
                LampOn(c.second) ? 1 : 0);
    }
}

std::vector<Shown> ShownCameras() {
    std::vector<Shown> all;
    for (const auto& c : Indexed()) {
        Shown& one = all.emplace_back();
        one.camera = c.second;
        one.lit = Lit(c.second);
        SC::ReadActive(c.second, one.active);
        one.lamp = LampOn(c.second);
        HalfUnits(c.second, one.aim);
        one.name = NameOf(c.second);
    }
    std::sort(all.begin(), all.end(), [](const Shown& l, const Shown& r) { return std::less<>{}(l.camera, r.camera); });
    return all;
}

const char* FirstChange(const std::vector<Shown>& was, const std::vector<Shown>& now) {
    if (was.size() != now.size()) return "how many there are";
    for (size_t i = 0; i < was.size(); ++i) {
        if (was[i].camera != now[i].camera) return "which there are";
        if (was[i].lit != now[i].lit) return "the lit one";
        if (was[i].active != now[i].active) return "one's switch";
        if (was[i].lamp != now[i].lamp) return "one's lamp";
        if (!std::equal(std::begin(was[i].aim), std::end(was[i].aim), std::begin(now[i].aim))) return "one's aim";
        if (was[i].name != now[i].name) return "one's name";
    }
    return nullptr;
}

void* NewCamera(const std::vector<void*>& before) {
    void* found = nullptr;
    for (const auto& c : Indexed()) {
        if (std::find(before.begin(), before.end(), c.second) != before.end()) continue;
        if (found) return nullptr;
        found = c.second;
    }
    return found;
}

bool LaptopHeld() {
    return DO::LocalHolds(kClaim) && DO::HolderOf(kClaim) == coop::players::Registry::Get().LocalPeerId();
}

void CancelVisit(Visit& v) {
    if (v.walk && v.walk->state.load() == 0) D::CancelBackgroundWalk(*v.walk);
    v = Visit{};
}

Going OpenLaptop(Visit& v, void* me, const char*& why) {
    if (LaptopHeld()) {
        v = Visit{};
        return Going::Done;
    }
    void* const laptop = v.sub ? v.laptop.Get() : BaseLaptop();
    void* const box = v.sub ? v.box.Get() : MemberObject(laptop, L"Box");
    if (!laptop || !box) {
        why = "the base's laptop and its Box";
        return v.sub ? Going::Failed : Going::Working;
    }
    switch (v.sub) {
    case 0: {
        v.laptop.Set(laptop);
        v.box.Set(box);
        if (InBox(box, me)) { v.sub = 2; return Going::Working; }
        v.ring = D::ReachableStandpoints(me, E::GetComponentLocation(box), kRingCm, kStandpoints, kReachCm);
        if (v.ring.empty()) { why = "no route reaches a point about the laptop's Box"; return Going::Failed; }
        v.walk = D::StartBackgroundWalk(v.ring[0], kReachCm, kWalkDeadlineS);
        v.sub = 1;
        why = "the walk to the laptop";
        return Going::Working;
    }
    case 1: {
        why = "the walk to the laptop";
        const int state = v.walk ? v.walk->state.load() : 2;
        if (state == 0) return Going::Working;
        if (state == 1 && InBox(box, me)) { v.walk.reset(); v.sub = 2; return Going::Working; }
        if (++v.stand >= v.ring.size()) { why = "no standpoint about the laptop's Box was reached"; return Going::Failed; }
        v.walk = D::StartBackgroundWalk(v.ring[v.stand], kReachCm, kWalkDeadlineS);
        return Going::Working;
    }
    case 2: {
        why = "the aim on the laptop's screen";
        if (!v.screen.Get()) v.screen.Set(MemberObject(laptop, L"boxScreen"));
        void* const screen = v.screen.Get();
        bool floppy = true, zip = true;
        if (!screen || !MemberFlag(laptop, L"use_floppybox", floppy) || !MemberFlag(laptop, L"use_zipBox", zip)) {
            why = "the laptop's screen box or its hitbox flags do not read";
            return Going::Failed;
        }
        // The game offers the enter while the aim is on boxScreen with neither hitbox flag set.
        void* const hit = E::ReadMainPlayerHitActor(me);
        const bool offered = hit == laptop && E::ReadMainPlayerHitComponent(me) == screen && !floppy && !zip;
        switch (v.aim.Tick(me, E::GetComponentLocation(screen), offered)) {
        case D::AimFan::State::Working: return Going::Working;
        case D::AimFan::State::Failed: why = "no pose put the aim on the laptop's screen"; return Going::Failed;
        case D::AimFan::State::Aimed: v.sub = 3; return Going::Working;
        }
        return Going::Working;
    }
    case 3:
        if (!ue_wrap::appliance::CallAction(laptop, me, kEnterAction)) {
            why = "the laptop's enter did not run";
            return Going::Failed;
        }
        v.sub = 4;
        [[fallthrough]];
    default:
        why = "the claim on the laptop";
        return Going::Working;
    }
}

void CloseScreen(void* me) { ue_wrap::device_screen::ForceExitInterface(me); }

void Refresh() { SC::CallLaptopCamRefresh(SC::LaptopWidget()); }

void SlotCameras(std::vector<void*>& out) {
    std::vector<void*> slots;
    SC::LaptopSlots(SC::LaptopWidget(), slots);
    for (void* slot : slots)
        if (void* const cam = SC::SlotCamOf(slot)) out.push_back(cam);
}

bool PressSlotOf(void* cam) {
    std::vector<void*> slots;
    SC::LaptopSlots(SC::LaptopWidget(), slots);
    for (void* slot : slots)
        if (cam && SC::SlotCamOf(slot) == cam) return SC::CallSlotPress(slot);
    return false;
}

bool TypeName(void* cam, const wchar_t* name) {
    std::vector<void*> slots;
    SC::LaptopSlots(SC::LaptopWidget(), slots);
    for (void* slot : slots)
        if (cam && SC::SlotCamOf(slot) == cam) return SC::CommitSlotName(slot, name);
    return false;
}

void* PickedCam() { return SC::LaptopCamOf(SC::LaptopWidget()); }

AimAt Variant(int v) { return v ? AimAt{-35.f, -35.f, 60.f} : AimAt{35.f, -5.f, 105.f}; }

bool AimIs(void* cam, int v) {
    float x = 0, y = 0, zoom = 0;
    if (!SC::ReadAim(cam, x, y, zoom)) return false;
    const AimAt want = Variant(v);
    return std::fabs(x - want.x) < 0.5f && std::fabs(y - want.y) < 0.5f && std::fabs(zoom - want.zoom) < 0.5f;
}

int VariantAway(void* cam) {
    float x = 0, y = 0, zoom = 0;
    SC::ReadAim(cam, x, y, zoom);
    const AimAt one = Variant(1);
    const bool nearOne = std::fabs(x - one.x) < 1.f || std::fabs(y - one.y) < 1.f || std::fabs(zoom - one.zoom) < 1.f;
    return nearOne ? 0 : 1;
}

bool MoveSliders(int v) {
    void* const widget = SC::LaptopWidget();
    const AimAt a = Variant(v);
    if (!SC::SetLaptopAimSliders(widget, a.x, a.y, a.zoom)) return false;
    const float values[3] = {a.x, a.y, a.zoom};
    bool ran = true;
    for (int axis = 0; axis < 3; ++axis) ran = SC::CallLaptopAimChanged(widget, axis, values[axis]) && ran;
    return ran;
}

bool ClickLamp() { return SC::CallLaptopLightClick(SC::LaptopWidget()); }

void* SpawnTv(void* me) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/prop_tv2.prop_tv2_C");
    ue_wrap::FVector at{};
    if (!cls || !E::TryGetActorLocation(me, at)) return nullptr;
    return E::SpawnActor(cls, {at.X + 120.f, at.Y, at.Z + 40.f});
}

std::wstring TvKeyOf(void* tv) {
    const std::wstring key = tv ? ue_wrap::prop::GetInteractableKeyString(tv) : std::wstring();
    return key == L"None" ? std::wstring() : key;
}

void* TvOfHash(uint16_t hash) {
    TvFind find{hash, nullptr};
    if (void* const cls = ue_wrap::object_index::ClassByName(L"prop_tv2_C"))
        ue_wrap::object_index::ForEachInstance(cls, &FindTv, &find);
    return find.tv;
}

std::wstring ScreenKey(void* tv) {
    MD::State st;
    if (!tv || !MD::ReadScreen(tv, st) || !st.isSecurity || !st.camera) return {};
    return IS::CameraKey(st.camera);
}

bool OpenTv(void* tv, void* me) {
    void* const mesh = ue_wrap::prop::GetStaticMesh(tv);
    ue_wrap::FVector at{};
    E::TryGetActorLocation(tv, at);
    return ue_wrap::prop_use::CallActionOptionIndex(tv, me, mesh, at, kEnterAction, mesh);
}

bool ShowOnTv(void* tv, void* cam) {
    MD::State st;
    if (!tv || !cam || !MD::ReadScreen(tv, st)) return false;
    st.isSecurity = true;
    st.camera = cam;
    return MD::ApplyScreen(tv, st);
}

bool SwitchOn(void* cam, void* me) {
    bool on = false;
    if (!SC::ReadActive(cam, on)) return false;
    if (!on) ue_wrap::appliance::CallAction(cam, me, SC::kUseAction);
    return SC::ReadActive(cam, on) && on;
}

void* SpawnCamera() {
    void* const cls =
        ue_wrap::asset_load::LoadObjectByPath(L"/Game/objects/prop_camera_bad.prop_camera_bad_C");
    const ue_wrap::FVector at = Beside(0.f, 150.f);
    const ue_wrap::FRotator rot{0.f, 0.f, 0.f};
    void* const cam = cls ? E::BeginDeferredSpawn(cls, at, rot) : nullptr;
    return cam && E::FinishDeferredSpawn(cam, at, rot) ? cam : nullptr;
}

void* SpawnKerfur() { return coop::dev::spawn_npc::SpawnAt(L"kerfurOmega_C", Beside(150.f, 150.f)); }

uint32_t LocalReds() {
    uint32_t bits = 0;
    if (coop::config::ResolveFlag(coop::config_registry::rows::camera_light_off)) bits |= kRedLight;
    if (coop::config::ResolveFlag(coop::config_registry::rows::camera_aim_off)) bits |= kRedAim;
    if (coop::config::ResolveFlag(coop::config_registry::rows::camera_name_off)) bits |= kRedName;
    if (coop::config::ResolveFlag(coop::config_registry::rows::camera_join_off)) bits |= kRedJoin;
    if (coop::config::ResolveFlag(coop::config_registry::rows::tv_camera_off)) bits |= kRedTv;
    if (coop::config::ResolveFlag(coop::config_registry::rows::kerfur_camera_key_off)) bits |= kRedKerfur;
    return bits;
}

}  // namespace coop::dev::laptop_camera_drill::detail
