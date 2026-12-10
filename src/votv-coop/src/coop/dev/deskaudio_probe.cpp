// coop/dev/deskaudio_probe.cpp -- [dev] whether a desk sound a peer pressed is heard in space, not across the base
// (row deskaudio_probe), for Ghezra/Multivoid issue 29. Both peers run it. The client presses a desk button as the desk's
// own helper does (the ping channel's SetSound+Play, unguarded, so the desk_snd lane forwards it); the host replays it, and
// at that replay, while the component still holds the falloff the play starts with, reads the played component:
// bAllowSpatialization, bOverrideAttenuation, its AttenuationSettings asset's radius and falloff distance, and the
// component's world location against the desk's. Then `rig: VERDICT deskaudio PASS|FAIL|INVALID`: PASS when the component
// is spatialized at the device and holds the near falloff (full within 3 m, silent past 20 m), FAIL when it is not
// spatialized, overrides its attenuation, holds none, holds another reach, or sits away from the desk. The verdict is
// the replay; the time bound only says INVALID. Red: deskaudio_att_off.

#include "coop/dev/deskaudio_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/desk_snd_fx.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_sound.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/desk/console_desk.h"
#include "ue_wrap/desk/desk_audio.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <string>

namespace coop::dev::deskaudio_probe {
namespace {

namespace R  = ue_wrap::reflection;
namespace CD = ue_wrap::console_desk;
namespace DA = ue_wrap::desk_audio;
namespace E  = ue_wrap::engine;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "deskaudio";
// The peers and the desk come with the world; the bound only says INVALID, for a press that never reached the host.
constexpr uint64_t kBoundMs = 300000;
// The press: the ping channel's one-shot with its own cue, the shape playPingSound plays.
constexpr int kPressComp = static_cast<int>(coop::net::DeskSndComp::PingSound);
constexpr const char* kPressCue = "newdesk_beep4";
// A desk sound component is a part of the desk: its world location is within this of the desk actor's.
constexpr float kAtDeviceCm = 500.f;
// How close a read distance must be to the near falloff's own.
constexpr float kSameCm = 1.f;

void* Obj(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    return off >= 0 ? *reinterpret_cast<void* const*>(static_cast<const char*>(obj) + off) : nullptr;
}

int Bool(void* obj, const wchar_t* name) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!obj || !R::FindBoolProperty(R::ClassOf(obj), name, off, mask)) return -1;
    return (static_cast<const uint8_t*>(obj)[off] & mask) ? 1 : 0;
}

std::wstring NameOf(void* obj) { return obj ? R::ToString(R::NameOf(obj)) : std::wstring(L"none"); }

uint64_t g_startAt = 0;
bool g_done = false;
bool g_observing = false;

// An attenuation asset's sphere radius and falloff distance as the engine reflects them; false when they do not read.
bool ReadFalloff(void* att, float& inner, float& falloff) {
    void* const st = att ? R::PropertyInnerStruct(R::ClassOf(att), L"Attenuation") : nullptr;
    const int32_t at = att ? R::FindPropertyOffset(R::ClassOf(att), L"Attenuation") : -1;
    if (!st || at < 0) return false;
    const uint8_t* const base = static_cast<const uint8_t*>(att) + at;
    bool gotInner = false, gotFalloff = false;
    for (void* s = st; s; s = R::SuperStructOf(s))
        for (const R::StructFieldInfo& f : R::EnumerateStructFields(s)) {
            if (f.name == L"AttenuationShapeExtents" && f.size >= 12) {
                inner = *reinterpret_cast<const float*>(base + f.offset);
                gotInner = true;
            } else if (f.name == L"FalloffDistance" && f.size >= 4) {
                falloff = *reinterpret_cast<const float*>(base + f.offset);
                gotFalloff = true;
            }
        }
    return gotInner && gotFalloff;
}

// The host's apply of a peer's desk sound: the press's own op on its own component is judged, any other (a loop's edge, a
// teardown, a real click) is not. A press that was dropped or did not play is a FAIL here, at its own event; the played
// component is judged as the engine will start it.
void OnReplay(uint8_t op, int comp, bool played) {
    if (g_done || op != static_cast<uint8_t>(coop::net::DeskSndOp::Play) || comp != kPressComp) return;
    g_done = true;
    if (!played) {
        RV::Say(kTag, RV::Outcome::Fail, "the host's replay of the client's press (comp %d, %s) did not play: the desk did not "
                "resolve there, or the component did not play", comp, kPressCue);
        return;
    }
    void* const desk = CD::Instance();
    void* const c = DA::Component(comp);
    if (!desk || !c) {
        RV::Say(kTag, RV::Outcome::Invalid, "the desk or its component %d did not resolve at the replay", comp);
        return;
    }
    const int spatial = Bool(c, L"bAllowSpatialization");
    const int overrides = Bool(c, L"bOverrideAttenuation");
    void* att = Obj(c, L"AttenuationSettings");
    if (!att) att = Obj(Obj(c, L"Sound"), L"AttenuationSettings");
    float inner = 0.f, falloff = 0.f;
    const bool gotFalloff = att && ReadFalloff(att, inner, falloff);
    ue_wrap::FVector at{}, deskAt{};
    const bool gotAt = E::TryGetComponentLocation(c, at) && E::TryGetActorLocation(desk, deskAt);
    const float away = gotAt ? std::sqrt((at.X - deskAt.X) * (at.X - deskAt.X) + (at.Y - deskAt.Y) * (at.Y - deskAt.Y) +
                                         (at.Z - deskAt.Z) * (at.Z - deskAt.Z))
                             : -1.f;
    UE_LOGI("[DESKAUDIO] replayed comp %d: spatial=%d overrideAtt=%d att=%ls full=%.0f silentPast=%.0f cm, %.0f cm from the desk",
            comp, spatial, overrides, NameOf(att).c_str(), inner, inner + falloff, away);
    if (spatial != 1)
        RV::Say(kTag, RV::Outcome::Fail, "comp %d is not spatialized (bAllowSpatialization=%d): heard at full volume everywhere",
                comp, spatial);
    else if (overrides != 0)
        RV::Say(kTag, RV::Outcome::Fail, "comp %d overrides its attenuation (bOverrideAttenuation=%d): the asset is not used",
                comp, overrides);
    else if (!att)
        RV::Say(kTag, RV::Outcome::Fail, "comp %d holds no attenuation settings: heard at full volume across the map", comp);
    else if (!gotFalloff || !gotAt)
        RV::Say(kTag, RV::Outcome::Invalid, "%ls's radius and falloff, or the component's place, did not read",
                NameOf(att).c_str());
    else if (std::fabs(inner - coop::prop_sound::kNearFullCm) > kSameCm ||
             std::fabs(inner + falloff - coop::prop_sound::kNearSilentCm) > kSameCm)
        RV::Say(kTag, RV::Outcome::Fail, "comp %d holds %ls, full within %.0f cm and silent past %.0f cm, not the near "
                "falloff's %.0f and %.0f: heard across the base", comp, NameOf(att).c_str(), inner, inner + falloff,
                coop::prop_sound::kNearFullCm, coop::prop_sound::kNearSilentCm);
    else if (away > kAtDeviceCm)
        RV::Say(kTag, RV::Outcome::Fail, "comp %d is %.0f cm from the desk: the sound is not at the device", comp, away);
    else
        RV::Say(kTag, RV::Outcome::Pass, "the replayed desk sound is spatialized %.0f cm from the desk, %ls full within %.0f cm, "
                "silent past %.0f cm", away, NameOf(att).c_str(), inner, inner + falloff);
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::deskaudio_probe);
    if (!on || g_done || !session || !session->running()) return;
    if (!g_observing) {
        g_observing = true;
        coop::desk_snd_fx::SetReplayObserver(&OnReplay);
    }
    if (!session->connected()) return;
    if (!g_startAt) g_startAt = ::GetTickCount64();
    // The client's press, once its desk stands and the lane's seam forwards what it plays: the event, never a clock.
    if (session->role() == coop::net::Role::Client && coop::desk_snd_fx::SeamsForwarding() &&
        CD::EnsureResolved() && DA::EnsureResolved()) {
        const bool ok = DA::ReplayPlay(kPressComp, kPressCue);
        UE_LOGI("[DESKAUDIO] the client pressed comp %d (%s): %s; the host's replay judges", kPressComp, kPressCue,
                ok ? "played" : "did not play");
        g_done = true;   // the client only presses: the host's replay is the verdict
        if (!ok) RV::Say(kTag, RV::Outcome::Invalid, "the press did not play on the client's own desk");
        return;
    }
    if (::GetTickCount64() - g_startAt <= kBoundMs) return;
    g_done = true;
    if (session->role() == coop::net::Role::Client)
        RV::Say(kTag, RV::Outcome::Invalid, "the desk and the audio seam did not come in %llu ms",
                static_cast<unsigned long long>(kBoundMs));
    else
        RV::Say(kTag, RV::Outcome::Invalid, "no peer's desk sound was replayed in %llu ms",
                static_cast<unsigned long long>(kBoundMs));
}

void OnDisconnect() {
    g_done = false;
    g_startAt = 0;
}

}  // namespace coop::dev::deskaudio_probe
