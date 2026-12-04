// coop/dev/fieldmask_drill_fields.cpp -- the record field-mask drill's class and its owned fields: what each peer reads off a
// copy, what the forging client writes, and the host's spawn. See coop/dev/fieldmask_drill.h.
//
// The owned fields are the ones the lanes declare (camera_toggle_intent, kerfus_state): the camera's active and isLight, the
// kerfus's active, searching and energy. Each is read and written raw, so a write here is the state a forging client's copy
// holds and no lane sees a press.

#include "fieldmask_drill_detail.h"

#include "coop/player/players_registry.h"
#include "coop/props/prop_record_claims.h"

#include "ue_wrap/actors/kerfus.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/devices/security_camera.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>
#include <string>

#include <wchar.h>

namespace coop::dev::fieldmask_drill::detail {

namespace R  = ue_wrap::reflection;
namespace sc = ue_wrap::security_camera;
namespace UK = ue_wrap::kerfus;
namespace E  = ue_wrap::engine;


namespace {

constexpr const wchar_t* kCameraPath = L"/Game/objects/prop_camera_bad.prop_camera_bad_C";
constexpr const wchar_t* kKerfusPath = L"/Game/objects/p_kerfus.p_kerfus_C";
constexpr const wchar_t* kGunPath = L"/Game/objects/prop_arirGun.prop_arirGun_C";
constexpr float kAheadCm = 150.f;   // the host's spawn stands this far ahead of its player

bool BoolBit(void* o, const wchar_t* name, int32_t& off, uint8_t& mask) {
    return R::FindBoolProperty(R::ClassOf(o), name, off, mask) && off >= 0;
}

bool ReadBool(void* o, const wchar_t* name, bool& on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!BoolBit(o, name, off, mask)) return false;
    on = (reinterpret_cast<const uint8_t*>(o)[off] & mask) != 0;
    return true;
}

bool WriteBool(void* o, const wchar_t* name, bool on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!BoolBit(o, name, off, mask)) return false;
    uint8_t& byte = reinterpret_cast<uint8_t*>(o)[off];
    byte = on ? static_cast<uint8_t>(byte | mask) : static_cast<uint8_t>(byte & ~mask);
    return true;
}

int32_t NameOff(void* cam) { return R::FindPropertyOffset(R::ClassOf(cam), L"cameraName"); }

}  // namespace

bool IsKerfusArm() { return ArmOf() == Arm::Kerfus; }
bool IsGunArm() { return ArmOf() == Arm::ClientKeep; }

// The clientkeep arm's claims, on a class no lane writes on a client: the arirGun's `opened` (bools[1][0]) is host-only and its
// `fired` (bools[1][1]) is kept on every peer, as if a state kind carried it. The claims live for the process: nothing withdraws
// them, and the run that set the arm ends with it.
void DeclareClaims() {
    namespace PC = coop::prop_record_claims;
    constexpr auto kBools = ue_wrap::save_record::RecordGroup::Bools;
    PC::DeclareFieldsOwnedElsewhere(kGunClass, {{kBools, 1, 0, 1}}, PC::KeepScope::HostOnly);
    PC::DeclareFieldsOwnedElsewhere(kGunClass, {{kBools, 1, 1, 1}}, PC::KeepScope::EveryPeer);
}

bool IsSubject(void* actor) {
    if (IsGunArm()) return actor && ::_wcsicmp(R::ClassNameOf(actor).c_str(), kGunClass) == 0;
    return IsKerfusArm() ? UK::IsKerfus(actor) : sc::IsCameraClass(actor);
}

bool Read(void* actor, Owned& out) {
    out = Owned{};
    if (!actor || !IsSubject(actor)) return false;
    bool a = false, b = false;
    if (IsGunArm()) {
        if (!ReadBool(actor, L"opened", a) || !ReadBool(actor, L"fired", b)) return false;
    } else if (IsKerfusArm()) {
        if (!UK::ReadActive(actor, a) || !ReadBool(actor, L"searching", b) || !UK::ReadEnergy(actor, out.e)) return false;
    } else {
        const int32_t off = NameOff(actor);
        if (!sc::ReadActive(actor, a) || !sc::ReadLight(actor, b) || off < 0) return false;
        out.name = ue_wrap::field_io::ReadFStringAt(actor, off);
    }
    out.a = a ? 1 : 0;
    out.b = b ? 1 : 0;
    out.ok = true;
    return true;
}

bool WriteBits(void* actor, bool a, bool b) {
    if (!actor || !IsSubject(actor)) return false;
    if (IsGunArm()) return WriteBool(actor, L"opened", a) && WriteBool(actor, L"fired", b);
    return IsKerfusArm() ? UK::WriteActive(actor, a) && WriteBool(actor, L"searching", b)
                         : sc::WriteActive(actor, a) && sc::WriteLight(actor, b);
}

// The forge writes the owned fields and the camera's name. The camera's other leaf fields (rot_X, rot_Y, Index_0) ride the
// record by design, as the sheet decides, so none is forged: a client's Index_0 still reaches the host's laptop list slot.
bool WriteForged(void* actor, const Owned& host) {
    if (!WriteBits(actor, host.a == 0, host.b == 0)) return false;
    if (IsKerfusArm()) return UK::WriteEnergy(actor, kForgedEnergy);
    const int32_t off = NameOff(actor);
    return off >= 0 && ue_wrap::field_io::WriteFStringField(actor, off, kForgedName);
}

bool Same(const Owned& got, const Owned& want) {
    if (!got.ok || !want.ok || got.a != want.a || got.b != want.b) return false;
    return !IsKerfusArm() || std::fabs(got.e - want.e) <= kEnergyEps;
}

bool Forged(const Owned& got, const Owned& want) {
    if (!got.ok || !want.ok || got.a == want.a || got.b == want.b) return false;
    return IsKerfusArm() ? got.e == kForgedEnergy : got.name == kForgedName;
}

std::string Text(const Owned& o) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%s=%d %s=%d%s", IsGunArm() ? "opened" : "active", o.a,
                  IsGunArm() ? "fired" : IsKerfusArm() ? "searching" : "isLight", o.b,
                  IsKerfusArm() ? (" energy=" + std::to_string(o.e)).c_str() : "");
    return buf;
}

void* SpawnSubject(void* me) {
    void* cls = ue_wrap::asset_load::LoadObjectByPath(IsGunArm() ? kGunPath : IsKerfusArm() ? kKerfusPath : kCameraPath);
    ue_wrap::FVector at{};
    if (!cls || !me || !E::TryGetActorLocation(me, at)) return nullptr;
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    return E::SpawnActor(cls, {at.X + fwd.X * kAheadCm, at.Y + fwd.Y * kAheadCm, at.Z + 30.f});
}

std::string Narrow(const std::wstring& w) {
    std::string s;
    for (wchar_t c : w) s.push_back(static_cast<char>(c & 0x7F));
    return s;
}

std::wstring Widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

std::string RefText(const std::wstring& key, const Owned& o) {
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%s %d %d %.2f", Narrow(key).c_str(), o.a, o.b, static_cast<double>(o.e));
    return buf;
}

bool ParseOwned(const std::string& text, Owned* out) {
    std::istringstream in(text);
    int a = 0, b = 0;
    float e = 0.f;
    if (!(in >> a >> b)) return false;
    in >> e;   // absent from the drop line, which names no energy
    if (out) {
        out->ok = true;
        out->a = a;
        out->b = b;
        out->e = e;
    }
    return true;
}

bool ParseRef(const std::string& text, std::wstring* key, Owned* out) {
    std::istringstream in(text);
    std::string k;
    if (!(in >> k)) return false;
    std::string rest;
    std::getline(in, rest);
    if (key) *key = Widen(k);
    return ParseOwned(rest, out);
}

}  // namespace coop::dev::fieldmask_drill::detail
