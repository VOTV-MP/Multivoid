// coop/dev/deskaudio_probe.cpp -- [dev] whether the signal desk's sound components are heard in space
// (row deskaudio_probe), for Ghezra/Multivoid issue 29. Once the desk exists and the desk_snd lane has tried
// the cursor loop's falloff for it: for each of the desk's audio components the desk_snd lane replays, and its signal
// sound, the component's bAllowSpatialization, bOverrideAttenuation and AttenuationSettings, and its sound's own
// AttenuationSettings (`[DESKAUDIO]`), then the verdict `rig: VERDICT deskaudio PASS|FAIL|INVALID`: PASS when all seven
// desk sound components hold one attenuation asset whose reach is near (full within its radius, silent within 50 m), FAIL
// when one holds none, they differ, or the reach is the game's own 155 m, INVALID when the radius and falloff did not read
// or the desk never came.

#include "coop/dev/deskaudio_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/desk_snd_fx.h"
#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/desk/console_desk.h"

#include <windows.h>

#include <cstdint>
#include <string>

namespace coop::dev::deskaudio_probe {
namespace {

namespace R  = ue_wrap::reflection;
namespace CD = ue_wrap::console_desk;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "deskaudio";
// The desk and its lane's decision come with the world; the bound only says INVALID, it never decides a verdict.
constexpr uint64_t kBoundMs = 300000;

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

// The farthest a desk sound may still be heard from, the verdict's bound: the near-field falloff is silent past 2000 cm; the
// game's own att_default reaches 15500.
constexpr float kHeardWithinCm = 5000.f;

// Every desk sound component's attenuation settings: one shared asset, whose reach is near.
void Judge(void* desk) {
    void* shared = nullptr;
    for (const wchar_t* field : {L"audio_coordKeyPress", L"audio_coordFail", L"audio_coordButtonSound",
                                 L"audio_coord_pingSound", L"corrds_loop", L"audio_coord_pingLoop", L"deny"}) {
        void* const att = Obj(Obj(desk, field), L"AttenuationSettings");
        if (!att) {
            RV::Say(kTag, RV::Outcome::Fail, "%ls holds no attenuation settings: it is heard at full volume across the map", field);
            return;
        }
        if (shared && att != shared) {
            RV::Say(kTag, RV::Outcome::Fail, "%ls holds %ls, not the %ls the others hold", field, NameOf(att).c_str(),
                    NameOf(shared).c_str());
            return;
        }
        shared = att;
    }
    float inner = 0.f, falloff = 0.f;
    if (!ReadFalloff(shared, inner, falloff)) {
        RV::Say(kTag, RV::Outcome::Invalid, "%ls's radius and falloff did not read", NameOf(shared).c_str());
        return;
    }
    if (inner + falloff > kHeardWithinCm)
        RV::Say(kTag, RV::Outcome::Fail, "the desk's sounds hold %ls, audible to %.0f cm: heard across the base",
                NameOf(shared).c_str(), inner + falloff);
    else
        RV::Say(kTag, RV::Outcome::Pass, "all seven desk sounds hold %ls: full within %.0f cm, silent past %.0f cm",
                NameOf(shared).c_str(), inner, inner + falloff);
}

}  // namespace

void Tick(coop::net::Session* session) {
    static const bool on = coop::config::ResolveFlag(coop::config_registry::rows::deskaudio_probe);
    if (!on || g_done || !session || !session->running()) return;
    if (!g_startAt) g_startAt = ::GetTickCount64();
    // The event: the desk stands and the desk_snd lane has tried its cursor loop's falloff (it took, was left without, or failed).
    void* const desk = CD::EnsureResolved() ? CD::Instance() : nullptr;
    if (!desk || coop::desk_snd_fx::CursorLoopDesk() != desk) {
        if (::GetTickCount64() - g_startAt > kBoundMs) {
            g_done = true;
            RV::Say(kTag, RV::Outcome::Invalid, "the desk and its cursor loop's falloff did not come in %llu ms",
                    static_cast<unsigned long long>(kBoundMs));
        }
        return;
    }
    g_done = true;
    for (const wchar_t* field : {L"audio_coordKeyPress", L"audio_coordFail", L"audio_coordButtonSound",
                                 L"audio_coord_pingSound", L"corrds_loop", L"audio_coord_pingLoop", L"deny",
                                 L"signalSound"}) {
        void* const comp = Obj(desk, field);
        void* const sound = Obj(comp, L"Sound");
        UE_LOGI("[DESKAUDIO] %ls: comp %ls spatial=%d overrideAtt=%d compAtt=%ls sound=%ls soundAtt=%ls", field,
                comp ? R::ClassNameOf(comp).c_str() : L"none", Bool(comp, L"bAllowSpatialization"),
                Bool(comp, L"bOverrideAttenuation"), NameOf(Obj(comp, L"AttenuationSettings")).c_str(),
                NameOf(sound).c_str(), NameOf(Obj(sound, L"AttenuationSettings")).c_str());
    }
    // The falloff itself: att_default's Attenuation struct, its falloff distance and its shape's extents.
    void* const att = Obj(Obj(desk, L"audio_coord_pingLoop"), L"AttenuationSettings");
    void* const inner = att ? R::PropertyInnerStruct(R::ClassOf(att), L"Attenuation") : nullptr;
    const int32_t at = att ? R::FindPropertyOffset(R::ClassOf(att), L"Attenuation") : -1;
    if (inner && at >= 0) {
        const uint8_t* const base = static_cast<const uint8_t*>(att) + at;
        // The struct and its parents (FSoundAttenuationSettings < FBaseAttenuationSettings), each one's own members.
        for (void* st = inner; st; st = R::SuperStructOf(st)) {
            for (const R::StructFieldInfo& f : R::EnumerateStructFields(st)) {
                if (f.name == L"FalloffDistance" || f.name == L"AttenuationShapeExtents" || f.name == L"DistanceAlgorithm" ||
                    f.name == L"AttenuationShape") {
                    const float* v = reinterpret_cast<const float*>(base + f.offset);
                    UE_LOGI("[DESKAUDIO] %ls.%ls = %.1f %.1f %.1f (size %d, byte %u)", NameOf(att).c_str(), f.name.c_str(),
                            f.size >= 4 ? v[0] : 0.f, f.size >= 12 ? v[1] : 0.f, f.size >= 12 ? v[2] : 0.f, f.size,
                            static_cast<unsigned>(base[f.offset]));
                }
            }
            int32_t off = -1;
            uint8_t mask = 0;
            if (R::FindBoolProperty(st, L"bAttenuate", off, mask))
                UE_LOGI("[DESKAUDIO] %ls.bAttenuate = %d", NameOf(att).c_str(), (base[off] & mask) ? 1 : 0);
        }
    }
    Judge(desk);
}

void OnDisconnect() {
    g_done = false;
    g_startAt = 0;
}

}  // namespace coop::dev::deskaudio_probe
