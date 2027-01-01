// coop/props/mynet_spark.cpp -- see mynet_spark.h.
//
// 0.9.0n. prop_kerfurOmega_mynet_C's ComponentHit, past an impulse of 1000: it stands itself up, takes a fifth of the hit back as
// speed, and throws eff_mynetEmitterStep at the point struck, its Z axis along the normal, and boltrix_mediumHit at its own place.

#include "mynet_spark.h"

#include "coop/player/players_registry.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/creature_presenter.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/hit_result.h"

#include <cmath>
#include <cstring>

namespace coop::mynet_spark {
namespace {
namespace E = ue_wrap::engine;
namespace R = ue_wrap::reflection;
constexpr float kSparkImpulse = 1000.f;  // the body's own test
constexpr float kSparkCm = 300.f;        // a struck point lies this near its place
constexpr int kSparkBias = 512;
}  // namespace

bool HardHit(const ue_wrap::script_gate::Call& c, ue_wrap::FVector& at) {
    static R::ParamOffset s_impulse(L"NormalImpulse"), s_hit(L"Hit");
    const int32_t imp = s_impulse.Of(c.function), off = s_hit.Of(c.function), size = R::FindParamSize(c.function, L"Hit");
    if (imp < 0 || off < 0 || size <= 0) return false;
    float v[3];
    std::memcpy(v, c.locals + imp, sizeof(v));
    if (!(v[0] * v[0] + v[1] * v[1] + v[2] * v[2] > kSparkImpulse * kSparkImpulse)) return false;
    ue_wrap::hit_result::Hit hit;
    const uint8_t* const out = ue_wrap::script_gate::OutParamPtr(c, off);
    if (!ue_wrap::hit_result::Parse(out ? out : c.locals + off, size, &hit)) return false;
    at = hit.location;
    return true;
}

bool Near(void* prop, const ue_wrap::FVector& at) {
    ue_wrap::FVector own{};
    if (!E::TryGetActorLocation(prop, own)) return false;
    const float dx = at.X - own.X, dy = at.Y - own.Y, dz = at.Z - own.Z;
    return dx * dx + dy * dy + dz * dz <= kSparkCm * kSparkCm;
}

int32_t Pack(void* prop, const ue_wrap::FVector& at) {
    ue_wrap::FVector own{};
    if (!E::TryGetActorLocation(prop, own)) own = at;
    const auto axis = [](float f) { return static_cast<int32_t>(std::lround(std::fmin(std::fmax(f, -511.f), 511.f))) + kSparkBias; };
    return (axis(at.X - own.X) << 20) | (axis(at.Y - own.Y) << 10) | axis(at.Z - own.Z);
}

void Show(void* prop, int32_t packed) {
    ue_wrap::FVector own{};
    if (!E::TryGetActorLocation(prop, own)) return;
    const auto axis = [packed](int shift) { return static_cast<float>(((packed >> shift) & 0x3FF) - kSparkBias); };
    const float x = axis(20), y = axis(10), z = axis(0), flat = std::sqrt(x * x + y * y);
    // A turn whose Z axis runs from the point to the prop.
    const ue_wrap::FRotator turn{-std::atan2(flat, -z) * 57.29578f, std::atan2(-y, -x) * 57.29578f, 0.f};
    void* const burst = ue_wrap::asset_load::LoadObjectByPath(L"/Game/particles/eff_mynetEmitterStep.eff_mynetEmitterStep");
    void* const bolt = ue_wrap::asset_load::LoadObjectByPath(L"/Game/pofin/boltrix_mediumHit.boltrix_mediumHit");
    void* const att = ue_wrap::asset_load::LoadObjectByPath(L"/Game/audio/misc/att_small.att_small");
    if (burst) ue_wrap::creature_presenter::SpawnEffectAt(prop, burst, {own.X + x, own.Y + y, own.Z + z}, turn, {1.f, 1.f, 1.f});
    if (bolt && att) E::PlaySoundAtLocation(prop, bolt, own, att);
}

bool InMyHand(void* prop) {
    E::MainPlayerGrabState gs{};
    void* const me = coop::players::Registry::Get().Local();
    return me && E::ReadMainPlayerGrabState(me, gs) && (gs.grabbingActor == prop || gs.holdingActor == prop);
}

}  // namespace coop::mynet_spark
