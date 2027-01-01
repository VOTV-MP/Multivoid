// coop/building/laid_candle.cpp -- see coop/building/laid_candle.h.

#include "coop/building/laid_candle.h"

#include "coop/element/registry.h"
#include "coop/net/session.h"  // kMaxPeers
#include "coop/player/players_registry.h"

#include "ue_wrap/core/call.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstring>

namespace coop::laid_candle {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace TR = ue_wrap::trace;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr float kLookRadiusUU = 2.f;  // the player's look is a sphere of this radius, and the game lays at its middle
constexpr float kCarrierUpUU = 1.f;   // what carries the candle is met from here above the place to here below it
constexpr float kCarrierDownUU = 5.f;
constexpr float kRadToDeg = 57.29578f;

float Dot(const FVector& a, const FVector& b) { return a.X * b.X + a.Y * b.Y + a.Z * b.Z; }
FVector Cross(const FVector& a, const FVector& b) {
    return {a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X};
}
bool Unit(FVector& v) {
    const float len = std::sqrt(Dot(v, v));
    if (!std::isfinite(len) || len < 1.e-4f) return false;
    v = {v.X / len, v.Y / len, v.Z / len};
    return true;
}

// The engine's MakeRotFromZX: Z kept, X as near as it can be.
bool RotFromZX(FVector z, FVector x, FRotator& out) {
    if (!Unit(z) || !Unit(x)) return false;
    if (std::fabs(Dot(z, x)) > 0.9999f) x = std::fabs(z.Z) < 0.9999f ? FVector{0.f, 0.f, 1.f} : FVector{1.f, 0.f, 0.f};
    FVector y = Cross(z, x);
    if (!Unit(y)) return false;
    x = Cross(y, z);
    out.Pitch = std::atan2(x.Z, std::sqrt(x.X * x.X + x.Y * x.Y)) * kRadToDeg;
    const float yaw = std::atan2(x.Y, x.X);
    out.Yaw = yaw * kRadToDeg;
    const FVector level{-std::sin(yaw), std::cos(yaw), 0.f};
    out.Roll = std::atan2(Dot(z, level), Dot(y, level)) * kRadToDeg;
    return true;
}

// The unit axis a candle stands along at `rot`: its own Z.
FVector UpOf(const FRotator& rot) {
    const float p = rot.Pitch / kRadToDeg, y = rot.Yaw / kRadToDeg, r = rot.Roll / kRadToDeg;
    return {-(std::cos(r) * std::sin(p) * std::cos(y) + std::sin(r) * std::sin(y)),
            std::cos(y) * std::sin(r) - std::cos(r) * std::sin(p) * std::sin(y), std::cos(r) * std::cos(p)};
}

// The thing under the candle, by the look's own sphere and channel, the players' bodies and the item left out.
void* CarrierAt(void* item, const FVector& at, const FRotator& rot) {
    void* bodies[coop::net::kMaxPeers] = {};
    const int n = coop::players::Registry::Get().LiveBodies(bodies, static_cast<int>(coop::net::kMaxPeers));
    const FVector up = UpOf(rot);
    TR::Hit hit{};
    const bool traced =
        TR::SphereHitChannel(item, {at.X + up.X * kCarrierUpUU, at.Y + up.Y * kCarrierUpUU, at.Z + up.Z * kCarrierUpUU},
                             {at.X - up.X * kCarrierDownUU, at.Y - up.Y * kCarrierDownUU, at.Z - up.Z * kCarrierDownUU},
                             kLookRadiusUU, 0, bodies, n, &hit);
    if (traced && hit.blocked) return hit.actor;
    UE_LOGW("laid_candle: HOST nothing carries a candle at %.1f %.1f %.1f, up %.2f %.2f %.2f (%s)", at.X, at.Y, at.Z, up.X, up.Y,
            up.Z, traced ? "the sweep is clear" : "the sweep did not run");
    return nullptr;
}

}  // namespace

bool IsPiece(void* actor) {
    if (!actor || !R::NameEquals(R::NameOf(R::ClassOf(actor)), kPieceClass)) return false;
    const EL::ElementId eid = EL::Registry::Get().EidForActor(actor);
    const EL::Element* const el = eid != EL::kInvalidId ? EL::Registry::Get().Get(eid) : nullptr;
    return el && el->GetType() == EL::ElementType::Building;
}

float TimeOf(void* actor) {
    static R::InstanceOffset sTime{L"time"};
    const int32_t off = actor && R::IsLive(actor) ? sTime.Of(actor) : -1;
    float time = 0.f;
    if (off >= 0) std::memcpy(&time, static_cast<const uint8_t*>(actor) + off, sizeof(time));
    return time > 0.f ? time : 0.f;
}

void ShowFlame(void* actor) {
    void* const fn = actor ? R::FindDispatchFunctionCached(R::ClassOf(actor), L"upd") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !ue_wrap::Call(actor, f))
        UE_LOGW("laid_candle: `upd` did not run on a candle's copy -- its flame may not show");
}

bool PlaceOf(void* player, const ue_wrap::hit_result::Hit& hit, float (&place)[6]) {
    FRotator rot{};
    if (!player || !hit.blocking || !RotFromZX(hit.normal, E::GetActorForwardVector(player), rot)) return false;
    const float at[6] = {hit.location.X + hit.normal.X * kLookRadiusUU, hit.location.Y + hit.normal.Y * kLookRadiusUU,
                         hit.location.Z + hit.normal.Z * kLookRadiusUU, rot.Pitch, rot.Yaw, rot.Roll};
    std::memcpy(place, at, sizeof(at));
    return true;
}

bool ModelOf(void* actor, uint8_t& model) {
    const int32_t off = actor && R::IsLive(actor) ? R::FindPropertyOffset(R::ClassOf(actor), L"type") : -1;
    if (off < 0) return false;
    int32_t type = -1;
    std::memcpy(&type, static_cast<const uint8_t*>(actor) + off, sizeof(type));
    if (type < 0 || type >= kModels) return false;
    model = static_cast<uint8_t>(type);
    return true;
}

bool Carried(void* item, const FVector& at, const FRotator& rot) { return CarrierAt(item, at, rot) != nullptr; }

void* Lay(void* item, const FVector& at, const FRotator& rot, uint8_t model) {
    void* const cls = ue_wrap::object_index::ClassByName(kPieceClass);
    const int32_t typeOff = cls ? R::FindPropertyOffset(cls, L"type") : -1;
    const int32_t carrierOff = cls ? R::FindPropertyOffset(cls, L"attach_object") : -1;
    if (typeOff < 0 || carrierOff < 0) {
        UE_LOGE("laid_candle: HOST candle_C or its properties did not resolve -- not laid");
        return nullptr;
    }
    void* const carrier = CarrierAt(item, at, rot);
    void* const candle = E::BeginDeferredSpawn(cls, at, rot, 1);
    if (!candle) return nullptr;
    const int32_t type = model;
    std::memcpy(static_cast<uint8_t*>(candle) + typeOff, &type, sizeof(type));
    std::memcpy(static_cast<uint8_t*>(candle) + carrierOff, &carrier, sizeof(carrier));  // its BeginPlay attaches it
    if (!E::FinishDeferredSpawn(candle, at, rot)) {
        UE_LOGE("laid_candle: HOST the candle did not finish its spawn -- destroyed, the item stays");
        E::DestroyActor(candle);
        return nullptr;
    }
    E::DestroyActor(item);
    return candle;
}

}  // namespace coop::laid_candle
