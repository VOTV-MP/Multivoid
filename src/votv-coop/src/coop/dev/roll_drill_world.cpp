// coop/dev/roll_drill_world.cpp -- the roll drill's reads of the world and its acts in it, on either peer; see
// coop/dev/roll_drill.h. Game thread.

#include "roll_drill_detail.h"

#include "building_state_drill_detail.h"  // CallAction

#include "coop/building/building_enrol.h"
#include "coop/building/building_state.h"
#include "coop/dev/director/director.h"
#include "coop/dev/director/input_stub.h"
#include "coop/element/building.h"
#include "coop/element/mirror_managers.h"  // BuildingMirrors
#include "coop/element/registry.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/engine/world_identity.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace coop::dev::roll_drill::detail {
namespace {

namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace BS = coop::building_state;
namespace EL = coop::element;
using ue_wrap::FRotator;
using ue_wrap::FVector;

constexpr float kDegToRad = 0.017453292f;
constexpr const wchar_t* kRugRoll    = L"/Game/objects/prop_rug.prop_rug_C";
constexpr const wchar_t* kRugRollC   = L"/Game/objects/prop_rug_c.prop_rug_c_C";
constexpr const wchar_t* kPostRoll   = L"/Game/objects/prop_poster.prop_poster_C";
constexpr const wchar_t* kPostRollC  = L"/Game/objects/prop_poster_c.prop_poster_c_C";
constexpr const wchar_t* kPosterPath = L"/Game/objects/poster.poster_C";
constexpr const wchar_t* kBoxPath    = L"/Game/objects/prop_box.prop_box_C";   // the crate the rug is laid on

bool NameAt(void* obj, const wchar_t* field, std::wstring& out) {
    const int32_t off = obj && R::IsLive(obj) ? R::FindPropertyOffset(R::ClassOf(obj), field) : -1;
    if (off < 0) return false;
    out = R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const uint8_t*>(obj) + off));
    return true;
}

void CollectPiece(void* ctx, void* actor, void*) {
    static_cast<std::vector<void*>*>(ctx)->push_back(actor);
}

bool IsPoster(const std::wstring& cls) {
    return BS::SameClassName(cls, L"poster_C") || BS::SameClassName(cls, L"poster_c_C");
}

struct RollWalk {
    void*               world;
    std::vector<void*>& out;
};

void CollectRoll(void* ctx, void* obj, int32_t) {
    auto& w = *static_cast<RollWalk*>(ctx);
    if (R::IsLive(obj) && !R::NameStartsWith(R::NameOf(obj), L"Default__") && ue_wrap::world_identity::WorldOf(obj) == w.world)
        w.out.push_back(obj);
}

// The quaternion of a turn, as the engine makes one of a rotator.
void Quat(const FRotator& r, float (&q)[4]) {
    const float p = r.Pitch * kDegToRad * 0.5f, y = r.Yaw * kDegToRad * 0.5f, o = r.Roll * kDegToRad * 0.5f;
    const float sp = std::sin(p), cp = std::cos(p), sy = std::sin(y), cy = std::cos(y), sr = std::sin(o), cr = std::cos(o);
    q[0] = cr * sp * sy - sr * cp * cy;
    q[1] = -cr * sp * cy - sr * cp * sy;
    q[2] = cr * cp * sy - sr * sp * cy;
    q[3] = cr * cp * cy + sr * sp * sy;
}

void* Spawn(const wchar_t* path, const FVector& at, const FRotator& rot, const wchar_t* typeName) {
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(path);
    if (!cls) return nullptr;
    void* const actor = E::BeginDeferredSpawn(cls, at, rot, 1);
    if (!actor) return nullptr;
    if (typeName) {
        const int32_t off = R::FindPropertyOffset(R::ClassOf(actor), L"name");
        if (off < 0) return nullptr;
        const R::FName name = ue_wrap::fname_utils::StringToFName(typeName);
        std::memcpy(static_cast<uint8_t*>(actor) + off, &name, sizeof(name));
    }
    return E::FinishDeferredSpawn(actor, at, rot) ? actor : nullptr;
}

}  // namespace

void* LocalPlayer() { return coop::players::Registry::Get().Local(); }

uint32_t EidOf(void* actor) {
    if (!actor) return 0;
    const EL::ElementId id = EL::Registry::Get().EidForActor(actor);
    return id == EL::kInvalidId ? 0u : static_cast<uint32_t>(id);
}

void* PropActor(uint32_t eid) {
    return eid ? EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Prop) : nullptr;
}

void* PieceActor(uint32_t eid) {
    if (!eid) return nullptr;
    if (auto* row = EL::BuildingMirrors().Get(eid)) return row->LiveActor();
    return EL::LiveActorOfType(static_cast<EL::ElementId>(eid), EL::ElementType::Building);
}

std::wstring KeyOf(void* actor) {
    return actor && R::IsLive(actor) ? ue_wrap::prop::GetInteractableKeyString(actor) : std::wstring();
}

std::wstring FileOf(void* actor) {
    std::wstring out;
    return NameAt(actor, L"filename", out) ? out : std::wstring(L"?");
}

std::wstring ClassOf(void* actor) { return actor && R::IsLive(actor) ? R::ClassNameOf(actor) : std::wstring(); }

std::string Hex(const std::wstring& text) {
    std::string hex;
    for (wchar_t c : text) {
        char unit[8];
        std::snprintf(unit, sizeof(unit), "%04x", static_cast<unsigned>(c));
        hex += unit;
    }
    return hex.empty() ? std::string("-") : hex;
}

std::wstring Unhex(const std::string& hex) {
    std::wstring out;
    for (size_t i = 0; i + 4 <= hex.size(); i += 4)
        out.push_back(static_cast<wchar_t>(std::strtoul(hex.substr(i, 4).c_str(), nullptr, 16)));
    return out;
}

std::string Vec(const FVector& v) { return TU::Text("%.2f %.2f %.2f", v.X, v.Y, v.Z); }

std::string PoseText(const Pose& p) { return Vec(p.at) + TU::Text(" %.2f %.2f %.2f", p.rot.Pitch, p.rot.Yaw, p.rot.Roll); }

bool ReadPose(std::istream& in, Pose& out) {
    return static_cast<bool>(in >> out.at.X >> out.at.Y >> out.at.Z >> out.rot.Pitch >> out.rot.Yaw >> out.rot.Roll);
}

float Dist(const FVector& a, const FVector& b) {
    return std::sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y) + (a.Z - b.Z) * (a.Z - b.Z));
}

float YawDiff(float a, float b) {
    float d = std::fmod(a - b, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    return std::fabs(d);
}

float AngleDiff(const FRotator& a, const FRotator& b) {
    float p[4], q[4];
    Quat(a, p);
    Quat(b, q);
    const float dot = std::fabs(p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3]);
    return 2.f * std::acos(dot > 1.f ? 1.f : dot) / kDegToRad;
}

bool Pieces(bool rug, std::vector<void*>& out) {
    std::vector<void*> all;
    if (!coop::building_enrol::WalkLivePieces(&CollectPiece, &all)) return false;
    out.clear();
    for (void* a : all) {
        const std::wstring cls = R::ClassNameOf(a);
        if (rug ? BS::IsRugName(cls) : IsPoster(cls)) out.push_back(a);
    }
    return true;
}

bool LetPiecesThrough() {
    for (const bool rug : {true, false}) {
        std::vector<void*> pieces;
        if (!Pieces(rug, pieces)) return false;
        for (void* piece : pieces) {
            FVector origin{}, extent{};
            // A piece let through before has no colliding bounds left.
            if (!E::GetActorBounds(piece, true, origin, extent) || extent.X <= 0.f) continue;
            UE_LOGI("roll-act: a %hs that stands let through, its colliding box %.0f x %.0f x %.0f uu", rug ? "rug" : "poster",
                    extent.X * 2.f, extent.Y * 2.f, extent.Z * 2.f);
            E::SetActorEnableCollision(piece, false);
        }
    }
    return true;
}

bool Rolls(bool rug, std::vector<void*>& out) {
    namespace OI = ue_wrap::object_index;
    void* const cls = ue_wrap::asset_load::LoadObjectByPath(rug ? kRugRoll : kPostRoll);
    if (!cls || !OI::IsSeeded() || OI::DrainAll() == SIZE_MAX || OI::Backlog() != 0) return false;
    out.clear();
    RollWalk w{ue_wrap::world_identity::CurrentWorld(), out};
    OI::ForEachInstanceOfKind(cls, &CollectRoll, &w);
    return true;
}

int LiveRollsKeyed(const std::wstring& key) {
    std::vector<void*> rugs, posters, candles, faucets;
    if (!Rolls(true, rugs) || !Rolls(false, posters) || !CandleItems(candles) || !FaucetItems(faucets)) return -1;
    int n = 0;
    for (const std::vector<void*>* list : {&rugs, &posters, &candles, &faucets})
        for (void* a : *list)
            if (KeyOf(a) == key) ++n;
    return n;
}

bool CountsText(std::string& out) {
    std::vector<void*> rugs, posters, rugRolls, posterRolls;
    if (!Pieces(true, rugs) || !Pieces(false, posters) || !Rolls(true, rugRolls) || !Rolls(false, posterRolls)) return false;
    out = TU::Text("%zu %zu %zu %zu", rugs.size(), posters.size(), rugRolls.size(), posterRolls.size());
    return true;
}

std::string FactsOf(void* piece) {
    Pose p;
    if (!piece || !E::TryGetActorLocation(piece, p.at) || !E::TryGetActorRotation(piece, p.rot)) return "-";
    int32_t type = -1;
    const int32_t off = R::FindPropertyOffset(R::ClassOf(piece), L"type");
    if (off >= 0) std::memcpy(&type, static_cast<const uint8_t*>(piece) + off, sizeof(type));
    const std::wstring cls = R::ClassNameOf(piece);
    return PoseText(p) + " " + std::string(cls.begin(), cls.end()) + " " + std::to_string(type) + " " + Hex(FileOf(piece));
}

bool ReadFacts(const std::string& facts, Pose& out, std::wstring& file) {
    std::istringstream in(facts);
    std::string cls, type, hex;
    if (!ReadPose(in, out) || !(in >> cls >> type >> hex)) return false;
    file = Unhex(hex);
    return true;
}

bool FactsMatch(void* piece, const std::string& facts, std::string& why) {
    Pose want, have;
    std::wstring wantFile, haveFile;
    const std::string mine = FactsOf(piece);
    std::istringstream a(facts), b(mine);
    std::string wantCls, wantType, wantHex, haveCls, haveType, haveHex;
    if (!ReadPose(a, want) || !(a >> wantCls >> wantType >> wantHex) || !ReadPose(b, have) ||
        !(b >> haveCls >> haveType >> haveHex)) {
        why = "the facts did not read: '" + mine + "' against '" + facts + "'";
        return false;
    }
    const bool sameCls = BS::SameClassName(std::wstring(wantCls.begin(), wantCls.end()),
                                           std::wstring(haveCls.begin(), haveCls.end()).c_str());
    if (Dist(want.at, have.at) > 1.f || AngleDiff(want.rot, have.rot) > 1.f || !sameCls || wantType != haveType ||
        wantHex != haveHex) {
        why = TU::Text("%.1f uu and %.1f deg from the host's, '%s' against '%s'", Dist(want.at, have.at),
                       AngleDiff(want.rot, have.rot), mine.c_str(), facts.c_str());
        return false;
    }
    return true;
}

bool PreviewOf(void* roll, bool poster, Pose& out) {
    if (IsFaucetItem(ClassOf(roll))) {
        // A faucet has none either: the game puts it at the look's own radius off the ground, a quarter turn from the player.
        ue_wrap::hit_result::Hit hit;
        FRotator body{};
        if (!ue_wrap::hit_result::ReadField(LocalPlayer(), L"hitResult", &hit) || !hit.blocking ||
            !E::TryGetActorRotation(LocalPlayer(), body))
            return false;
        out.at = {hit.location.X + 2.f * hit.normal.X, hit.location.Y + 2.f * hit.normal.Y, hit.location.Z + 2.f * hit.normal.Z};
        out.rot = {0.f, body.Yaw + 90.f, 0.f};
        return true;
    }
    if (IsCandleItem(ClassOf(roll))) {
        // A candle has no preview: on a level floor the game stands it 2 cm up, the look's own radius, turned as the player is.
        ue_wrap::hit_result::Hit hit;
        FRotator body{};
        if (!ue_wrap::hit_result::ReadField(LocalPlayer(), L"hitResult", &hit) || !hit.blocking || hit.normal.Z < 0.999f ||
            !E::TryGetActorRotation(LocalPlayer(), body))
            return false;
        out.at = {hit.location.X, hit.location.Y, hit.location.Z + 2.f};
        out.rot = {0.f, body.Yaw, 0.f};
        return true;
    }
    static R::InstanceOffset sSpawnLoc{L"spawnLoc"}, sDecal{L"Decal"};
    const int32_t off = roll && R::IsLive(roll) ? (poster ? sDecal : sSpawnLoc).Of(roll) : -1;
    if (off < 0) return false;
    void* component = nullptr;
    std::memcpy(&component, static_cast<const uint8_t*>(roll) + off, sizeof(component));
    return component && R::IsLive(component) && E::TryGetComponentLocation(component, out.at) &&
           E::TryGetComponentWorldRotation(component, out.rot);
}

FVector Ahead(const FVector& from, float yaw, float dist) {
    return {from.X + std::cos(yaw * kDegToRad) * dist, from.Y + std::sin(yaw * kDegToRad) * dist, from.Z};
}

bool FloorAt(const FVector& from, float yaw, float dist, FVector& out) {
    const FVector at = Ahead(from, yaw, dist);
    ue_wrap::trace::Hit hit;
    if (!LocalPlayer() ||
        !ue_wrap::trace::LineHitStatDyn(LocalPlayer(), {at.X, at.Y, at.Z + 50.f}, {at.X, at.Y, at.Z - 400.f}, &hit) || !hit.blocked)
        return false;
    out = hit.point;
    return true;
}

float RoundFrom(float preferred, int step) {
    return preferred + 10.f * static_cast<float>((step + 1) / 2) * (step % 2 ? 1.f : -1.f);
}

bool ClearView(const FVector& point) {
    void* const player = LocalPlayer();
    FVector cam{};
    if (!player || !E::ReadMainPlayerCameraLocation(player, cam)) return false;
    void* const own[] = {player, HeldRoll()};
    ue_wrap::trace::Hit hit;
    // On past the point, so that the surface it lies on ends the line.
    const FVector past{point.X + (point.X - cam.X) * 0.1f, point.Y + (point.Y - cam.Y) * 0.1f,
                       point.Z + (point.Z - cam.Z) * 0.1f};
    return ue_wrap::trace::LineHitChannel(player, cam, past, 0, own, own[1] ? 2 : 1, &hit) && hit.blocked &&
           Dist(hit.point, point) < 10.f;
}

bool ClearFloor(const FVector& from, float yaw, float dist, FVector& out) {
    for (int step = 0; step < kRoundSteps; ++step)
        if (FloorAt(from, RoundFrom(yaw, step), dist, out) && ClearView(out)) return true;
    return false;
}

void* SpawnRollAt(bool rug, bool custom, const FVector& at) {
    const wchar_t* const path = rug ? (custom ? kRugRollC : kRugRoll) : (custom ? kPostRollC : kPostRoll);
    // A plain rug's type is read from its name.
    return Spawn(path, at, {}, rug && !custom ? L"rug_3" : nullptr);
}

void* SpawnBoxAt(const FVector& at) { return Spawn(kBoxPath, at, {}, nullptr); }

void* SpawnPosterAt(const FVector& at, float yaw) { return Spawn(kPosterPath, at, {0.f, yaw, 0.f}, nullptr); }

bool AimAt(const FVector& at) {
    void* const player = LocalPlayer();
    FVector cam{};
    void* const ctrl = player ? E::GetController(player) : nullptr;
    if (!ctrl || !E::ReadMainPlayerCameraLocation(player, cam)) return false;
    E::SetControlRotation(ctrl, coop::director::LookAt(cam, at));
    return true;
}

bool PressFire() {
    static coop::director::InputStub press{L"InpActEvt_fire_K2Node_InputActionEvent_58"};
    static coop::director::InputStub release{L"InpActEvt_fire_K2Node_InputActionEvent_59"};
    void* const player = LocalPlayer();
    if (!player) return false;
    const bool down = coop::director::PressInputEvent(player, press);
    const bool up = coop::director::PressInputEvent(player, release);
    return down && up;
}

void Settle(int polls) {
    TU::Poll("the frames after the event", 60, [&] { return --polls < 0; });
}

E::MainPlayerGrabState Hands() {
    E::MainPlayerGrabState state{};
    E::ReadMainPlayerGrabState(LocalPlayer(), state);
    return state;
}

bool IsPosterRoll(const std::wstring& cls) {
    return BS::SameClassName(cls, L"prop_poster_C") || BS::SameClassName(cls, L"prop_poster_c_C");
}

bool IsCandleItem(const std::wstring& cls) { return BS::SameClassName(cls, L"prop_candle_C"); }

void* HeldRoll() {
    void* const held = Hands().holdingActor;
    const std::wstring cls = ClassOf(held);
    return held && (BS::SameClassName(cls, L"prop_rug_C") || BS::SameClassName(cls, L"prop_rug_c_C") || IsPosterRoll(cls) ||
                    IsCandleItem(cls) || IsFaucetItem(cls))
               ? held
               : nullptr;
}

uint32_t RefusalLines() {
    namespace HF = coop::hint_feed;
    const HF::KindTally t = HF::Read().byKind[static_cast<size_t>(HF::Kind::Refusal)];
    return static_cast<uint32_t>(t.popup + t.chat + t.hidden + t.silenced);
}

}  // namespace coop::dev::roll_drill::detail
