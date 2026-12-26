// harness/autotest/media_drill_device.cpp -- see harness/autotest/media_drill.h.

#include "media_drill.h"

#include "disc_drills.h"  // co-located private header (src tree, not include/)
#include "harness/autotest/peer_signal.h"

#include "coop/dev/rig_asset_folder.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/session/rig_verdict.h"
#include "coop/world/media_device_sync.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/actors/prop_use.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflected_offset.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/world/media_device.h"
#include "ue_wrap/world/world_singleton.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace harness::autotest::media_drill {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;
using disc_drill::OnGameThread;

constexpr uint8_t kActionOpen = 4;   // the use key's action on a TV

void* Interface() {
    void* player = coop::players::Registry::Get().Local();
    const int32_t off = player ? ue_wrap::reflected_offset::MainPlayer_activeInterface() : -1;
    void* widget = nullptr;
    if (off >= 0) std::memcpy(&widget, static_cast<const uint8_t*>(player) + off, sizeof(widget));
    return widget && R::IsLive(widget) ? widget : nullptr;
}

}  // namespace

const wchar_t* const kStopButton = L"BndEvt__umg_onlineRadio_Button_stop_K2Node_ComponentBoundEvent_1_OnButtonClickedEvent__DelegateSignature";
const wchar_t* const kPlayButton = L"BndEvt__umg_onlineRadio_Button_play_K2Node_ComponentBoundEvent_0_OnButtonClickedEvent__DelegateSignature";
const wchar_t* const kModeButton = L"BndEvt__umg_onlineRadio_Button_104_K2Node_ComponentBoundEvent_2_OnButtonClickedEvent__DelegateSignature";

bool Matches(const MD::State& s, const Expect& e) {
    return (e.channel == kKeepChannel || s.channel == e.channel) && s.track == e.track && s.playing == e.playing &&
           (e.mode < 0 || s.mode == e.mode) &&
           (!e.picture || (s.volume == kVolume && std::fabs(s.brightness - kBrightness) < 0.01f && s.squeezeX == kSqueezeX &&
                           s.squeezeY == kSqueezeY));
}

std::string Describe(const MD::State& s) {
    return "channel=" + std::to_string(s.channel) + " track=" + std::to_string(s.track) + " playing=" + std::to_string(s.playing) +
           " mode=" + std::to_string(s.mode) + " volume=" + std::to_string(s.volume) + " brightness=" + std::to_string(s.brightness) +
           " squeeze=" + std::to_string(s.squeezeX) + "," + std::to_string(s.squeezeY) + " seconds=" + std::to_string(s.ticks / 10000000);
}

void* Find(const std::string& key) { return coop::media_device_sync::DeviceOf(std::wstring(key.begin(), key.end())); }

bool IsReady(const std::string& key) {
    void* const device = Find(key);
    return device && MD::IsReady(device);
}

bool IsOpen(const std::string& key) {
    void* const device = Find(key);
    return device && MD::IsOpen(device);
}

namespace {

// A parameterless Blueprint event of `object`, run as the engine's own dispatch runs it.
bool RunEvent(void* object, const wchar_t* name) {
    void* const fn = object ? R::FindDispatchFunctionCached(R::ClassOf(object), name) : nullptr;
    if (!fn) return false;
    ue_wrap::ParamFrame f(fn);
    return f.valid() && ue_wrap::Call(object, f);
}

// What a TV's own Blueprint holds that its interface needs.
std::string TvFacts(void* tv) {
    const auto live = [&](const wchar_t* name) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(tv), name);
        void* p = nullptr;
        if (off >= 0) std::memcpy(&p, static_cast<const uint8_t*>(tv) + off, sizeof(p));
        return p && R::IsLive(p) ? 1 : 0;
    };
    int32_t off = -1;
    uint8_t mask = 0;
    const int powered = R::FindBoolProperty(R::ClassOf(tv), L"powered", off, mask) && off >= 0 && mask &&
                                (static_cast<const uint8_t*>(tv)[off] & mask)
                            ? 1
                            : 0;
    char text[96];
    std::snprintf(text, sizeof(text), "powered=%d dynmat=%d interface=%d mediaPlayer=%d", powered, live(L"dynmat"),
                  live(L"interface"), live(L"mediaPlayer"));
    return text;
}

}  // namespace

bool PrepareCatalog(const char* tag) {
    std::string why;
    std::string dir;
    bool ok = false;
    OnGameThread([&] {
        if (!coop::dev::rig_asset_folder::Check(&dir, &why)) return;
        void* const gamemode = ue_wrap::world_singleton::Gamemode();  // the running world's, the one Check read
        // The fill is the game's: the events read the folder lib_C::GetAssetFolder names, which is this property when it is set.
        ok = RunEvent(gamemode, L"import_radio") && RunEvent(gamemode, L"import_tv");
    });
    if (!why.empty()) {
        coop::rig_verdict::Say(tag, coop::rig_verdict::Outcome::Invalid, "%s", why.c_str());
        return false;
    }
    if (!ok) {
        coop::rig_verdict::Say(tag, coop::rig_verdict::Outcome::Invalid, "the game's import_radio and import_tv events did not run");
        return false;
    }
    UE_LOGI("media-drill: the asset folder is '%hs'; the radio and TV lists are refilled from it", dir.c_str());
    return true;
}

void PowerOn(const std::string& key) {
    OnGameThread([&] {
        void* tv = Find(key);
        int32_t off = -1;
        uint8_t mask = 0;
        if (!tv || !R::FindBoolProperty(R::ClassOf(tv), L"powered", off, mask) || off < 0 || !mask) return;
        static_cast<uint8_t*>(tv)[off] |= mask;
    });
}

std::string Spawn(bool tv, float sideCm, int besideSlot) {
    std::string key;
    OnGameThread([&] {
        void* cls = ue_wrap::asset_load::LoadObjectByPath(tv ? L"/Game/objects/prop_tv2.prop_tv2_C"
                                                              : L"/Game/objects/prop_radio_internet.prop_radio_internet_C");
        void* player = nullptr;
        if (besideSlot == 0) {
            player = coop::players::Registry::Get().Local();
        } else if (coop::RemotePlayer* const puppet = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(besideSlot))) {
            if (puppet->valid()) player = puppet->GetActor();
        }
        ue_wrap::FVector me{};
        if (!cls || !player || !E::TryGetActorLocation(player, me)) return;
        void* device = E::SpawnActor(cls, {me.X + 120.f, me.Y + sideCm, me.Z + 40.f});
        const std::wstring k = device ? ue_wrap::prop::GetInteractableKeyString(device) : L"";
        if (!k.empty() && k != L"None") key.assign(k.begin(), k.end());
    });
    return key;
}

float DistanceCm(const std::string& key) {
    float cm = -1.f;
    OnGameThread([&] {
        void* const device = Find(key);
        void* const local = coop::players::Registry::Get().Local();
        ue_wrap::FVector me{}, at{};
        if (!device || !local || !E::TryGetActorLocation(local, me) || !E::TryGetActorLocation(device, at)) return;
        const float x = me.X - at.X, y = me.Y - at.Y, z = me.Z - at.Z;
        cm = std::sqrt(x * x + y * y + z * z);
    });
    return cm;
}

bool Catalog(const std::string& key, uint64_t& first, uint64_t& second) {
    OnGameThread([&] {
        void* device = Find(key);
        first = device ? MD::CatalogTrack(device, 0) : 0;
        second = device ? MD::CatalogTrack(device, 1) : 0;
    });
    return first && second && first != second;
}

coop::media_device_sync::Counters Counters() {
    coop::media_device_sync::Counters c;
    OnGameThread([&] { c = coop::media_device_sync::Read(); });
    return c;
}

bool ReadDevice(const std::string& key, MD::State& s) {
    bool read = false;
    OnGameThread([&] {
        void* device = Find(key);
        read = device && MD::Read(device, s);
    });
    return read;
}

bool AnswerOf(const std::string& key, uint32_t after, const Expect& expect, coop::media_device_sync::SentRecord& rec) {
    return coop::media_device_sync::LastSent(std::wstring(key.begin(), key.end()), rec) && rec.number > after &&
           Matches(rec.state, expect);
}

bool AwaitSignal(const char* name, const char* endName, std::string& text) {
    bool have = false;
    std::string end;
    harness::autotest::peer_signal::WaitFor(name, kStepSec, [&] {
        have = harness::autotest::peer_signal::Peek(name, text);
        return have || harness::autotest::peer_signal::Peek(endName, end);
    });
    return have;
}

void OpenInterface(const std::string& key) {
    OnGameThread([&] {
        void* device = Find(key);
        void* local = coop::players::Registry::Get().Local();
        if (!device || !local) return;
        if (MD::KindOf(device) == MD::Kind::Tv) {
            ue_wrap::FVector at{};
            if (!E::TryGetActorLocation(device, at)) return;
            void* mesh = ue_wrap::prop::GetStaticMesh(device);
            const bool called = ue_wrap::prop_use::CallActionOptionIndex(device, local, mesh, at, kActionOpen, mesh);
            // The TV's action 4 does nothing without its dynamic material, which its BeginPlay makes: the line says which it lacked.
            UE_LOGI("media-drill: the TV's action 4 called=%d, its interface up=%d; %hs", called ? 1 : 0, Interface() ? 1 : 0, TvFacts(device).c_str());
            return;
        }
        void* fn = R::FindDispatchFunctionCached(R::ClassOf(device), L"useRadio");
        if (!fn) return;
        ue_wrap::ParamFrame f(fn);
        if (f.valid() && f.Set<void*>(L"target", local)) ue_wrap::Call(device, f);
    });
}

bool InterfaceUp() {
    bool up = false;
    OnGameThread([&] { up = Interface() != nullptr; });
    return up;
}

void CloseInterface() {
    OnGameThread([&] {
        if (void* widget = Interface()) ue_wrap::component_calls::CallParamlessNamed(widget, L"quit");
    });
}

void Button(const wchar_t* name) {
    OnGameThread([&] {
        if (void* widget = Interface()) ue_wrap::component_calls::CallParamlessNamed(widget, name);
    });
}

void SetChannel(int32_t channel) {
    OnGameThread([&] {
        void* widget = Interface();
        void* fn = widget ? R::FindDispatchFunctionCached(R::ClassOf(widget), L"setChannel") : nullptr;
        if (!fn) {
            UE_LOGW("media-drill: no interface open to take a channel");
            return;
        }
        ue_wrap::ParamFrame f(fn);
        if (f.valid() && f.Set<int32_t>(L"add", channel)) ue_wrap::Call(widget, f);
    });
}

void SetPicture(const std::string& key) {
    OnGameThread([&] {
        MD::State s;
        void* device = Find(key);
        if (!device || !MD::Read(device, s)) return;
        s.volume = kVolume;
        s.brightness = kBrightness;
        s.squeezeX = kSqueezeX;
        s.squeezeY = kSqueezeY;
        MD::ApplyState(device, s);
    });
}

void Pick(const std::string& key, uint64_t track, bool playing, int32_t channel) {
    OnGameThread([&] {
        void* device = Find(key);
        MD::State s;
        if (!device) return;
        MD::Read(device, s);  // the mode and the picture it has
        if (channel != kKeepChannel) s.channel = channel;
        s.track = track;
        s.ticks = 0;
        s.playing = playing;
        MD::ApplyState(device, s);
    });
}

}  // namespace harness::autotest::media_drill
