// ue_wrap/engine/engine_physics_asset.cpp -- see ue_wrap/engine/engine_physics_asset.h.

#include "ue_wrap/engine/engine_physics_asset.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <wchar.h>

namespace ue_wrap::engine::physics_asset {
namespace {

namespace R = reflection;

struct Layout {
    bool ok = false;
    int32_t setupOff = -1;                          // PhysicsAsset::ConstraintSetup
    int32_t instOff = -1;                           // PhysicsConstraintTemplate::DefaultInstance
    int32_t bone1 = -1, bone2 = -1, pos1 = -1, pos2 = -1, pri1 = -1, sec1 = -1, pri2 = -1, sec2 = -1;  // in the instance
    int32_t profile = -1;                           // FConstraintInstance::ProfileInstance
    int32_t disableByte = -1;                       // in the profile
    uint8_t disableMask = 0;
    int32_t cone = -1, coneSize = 0, twist = -1, twistSize = 0;  // in the profile
    void* coneSt = nullptr;                          // the ConeLimit and TwistLimit structs
    void* twistSt = nullptr;
    void* profSt = nullptr;                          // the ConstraintProfileProperties struct
};

// The angular-limit members, each at an offset inside ConeLimit or TwistLimit (-1: not reflected).
struct AngLayout {
    bool tried = false;
    bool ok = false;  // the three degree members resolved
    int32_t swing1 = -1, swing2 = -1, twist = -1;
    int32_t swing1Motion = -1, swing2Motion = -1, twistMotion = -1;
    int32_t coneStiff = -1, coneDamp = -1, twistStiff = -1, twistDamp = -1;
    int32_t coneSoftByte = -1, twistSoftByte = -1;
    uint8_t coneSoftMask = 0, twistSoftMask = 0;
};

// The linear-limit members, each at an offset inside ProfileInstance.LinearLimit (-1: not reflected).
struct LinLayout {
    bool tried = false;
    bool ok = false;  // the three motions resolved
    int32_t linear = -1;  // LinearLimit inside the profile
    int32_t limit = -1, xMotion = -1, yMotion = -1, zMotion = -1;
    int32_t stiff = -1, damp = -1;
    int32_t softByte = -1;
    uint8_t softMask = 0;
};

// The projection members, each at an offset inside the profile (-1: not reflected).
struct ProjLayout {
    bool tried = false;
    bool ok = false;  // at least one member resolved
    int32_t linTol = -1, angTol = -1, linAlpha = -1, angAlpha = -1;
    int32_t enableByte = -1, softByte = -1;
    uint8_t enableMask = 0, softMask = 0;
};

// The body setups' solver iteration members: SkeletalBodySetups in the asset, DefaultInstance in a setup, the two bytes in it.
struct BodyLayout {
    bool tried = false;
    bool ok = false;
    int32_t setups = -1, defInst = -1, position = -1, velocity = -1;
};

Layout g_layout;
AngLayout g_ang;
LinLayout g_lin;
ProjLayout g_proj;
BodyLayout g_body;
bool g_tried = false;

// A member of a struct by name, with its size; false (logged once) when it is absent or has another size.
bool Member(void* st, const wchar_t* owner, const wchar_t* name, int32_t wantSize, int32_t& off, int32_t* sizeOut = nullptr) {
    for (const R::StructFieldInfo& f : R::EnumerateStructFields(st)) {
        if (::_wcsicmp(f.name.c_str(), name) != 0) continue;
        if (wantSize > 0 && f.size != wantSize) {
            UE_LOGW("physics_asset: %ls.%ls is %d bytes, not the %d the access assumes", owner, name, f.size, wantSize);
            return false;
        }
        off = f.offset;
        if (sizeOut) *sizeOut = f.size;
        return true;
    }
    UE_LOGW("physics_asset: %ls has no member %ls", owner, name);
    return false;
}

bool Resolve() {
    if (g_tried) return g_layout.ok;
    g_tried = true;
    Layout l;
    void* assetCls = R::FindClass(L"PhysicsAsset");
    void* tmplCls = R::FindClass(L"PhysicsConstraintTemplate");
    if (!assetCls || !tmplCls) {
        UE_LOGW("physics_asset: class PhysicsAsset=%p PhysicsConstraintTemplate=%p did not resolve", assetCls, tmplCls);
        return false;
    }
    l.setupOff = R::FindPropertyOffset(assetCls, L"ConstraintSetup");
    l.instOff = R::FindPropertyOffset(tmplCls, L"DefaultInstance");
    void* inst = R::PropertyInnerStruct(tmplCls, L"DefaultInstance");
    if (l.setupOff < 0 || l.instOff < 0 || !inst) {
        UE_LOGW("physics_asset: ConstraintSetup=%d DefaultInstance=%d (struct %p) did not resolve", l.setupOff, l.instOff, inst);
        return false;
    }
    const wchar_t* ci = L"ConstraintInstance";
    if (!Member(inst, ci, L"ConstraintBone1", 8, l.bone1) || !Member(inst, ci, L"ConstraintBone2", 8, l.bone2) ||
        !Member(inst, ci, L"Pos1", 12, l.pos1) || !Member(inst, ci, L"Pos2", 12, l.pos2) ||
        !Member(inst, ci, L"PriAxis1", 12, l.pri1) || !Member(inst, ci, L"SecAxis1", 12, l.sec1) ||
        !Member(inst, ci, L"PriAxis2", 12, l.pri2) || !Member(inst, ci, L"SecAxis2", 12, l.sec2) ||
        !Member(inst, ci, L"ProfileInstance", 0, l.profile)) {
        return false;
    }
    void* prof = R::PropertyInnerStruct(inst, L"ProfileInstance");
    if (!prof) {
        UE_LOGW("physics_asset: ConstraintInstance.ProfileInstance has no struct");
        return false;
    }
    const wchar_t* cp = L"ConstraintProfileProperties";
    void* coneSt = R::PropertyInnerStruct(prof, L"ConeLimit");
    void* twistSt = R::PropertyInnerStruct(prof, L"TwistLimit");
    if (!coneSt || !twistSt || !Member(prof, cp, L"ConeLimit", 0, l.cone, &l.coneSize) ||
        !Member(prof, cp, L"TwistLimit", 0, l.twist, &l.twistSize)) {
        UE_LOGW("physics_asset: ProfileInstance.ConeLimit (%p) or TwistLimit (%p) did not resolve", coneSt, twistSt);
        return false;
    }
    if (R::StructSize(coneSt) != l.coneSize || R::StructSize(twistSt) != l.twistSize) {
        UE_LOGW("physics_asset: ConeLimit/TwistLimit struct size %d/%d differs from the member size %d/%d",
                R::StructSize(coneSt), R::StructSize(twistSt), l.coneSize, l.twistSize);
        return false;
    }
    if (!R::FindBoolProperty(prof, L"bDisableCollision", l.disableByte, l.disableMask)) {
        UE_LOGW("physics_asset: ProfileInstance.bDisableCollision did not resolve");
        return false;
    }
    l.coneSt = coneSt;
    l.twistSt = twistSt;
    l.profSt = prof;
    l.ok = true;
    g_layout = l;
    UE_LOGI("physics_asset: layout resolved: ConstraintSetup +%d, DefaultInstance +%d, bones +%d/+%d, Pos1 +%d, Pos2 +%d, "
            "ProfileInstance +%d (bDisableCollision +%d mask 0x%02X, ConeLimit +%d x%d, TwistLimit +%d x%d)",
            l.setupOff, l.instOff, l.bone1, l.bone2, l.pos1, l.pos2, l.profile, l.disableByte, l.disableMask, l.cone,
            l.coneSize, l.twist, l.twistSize);
    return true;
}

// A member of a struct or of the structs it derives from, by name, with the size the access assumes.
bool MemberInChain(void* st, const wchar_t* name, int32_t wantSize, int32_t& off) {
    for (void* c = st; c; c = R::SuperStructOf(c)) {
        for (const R::StructFieldInfo& f : R::EnumerateStructFields(c)) {
            if (::_wcsicmp(f.name.c_str(), name) != 0) continue;
            if (f.size != wantSize) return false;
            off = f.offset;
            return true;
        }
    }
    return false;
}

bool BoolInChain(void* st, const wchar_t* name, int32_t& byteOff, uint8_t& mask) {
    for (void* c = st; c; c = R::SuperStructOf(c)) {
        if (R::FindBoolProperty(c, name, byteOff, mask)) return true;
    }
    return false;
}

// The angular-limit members, found once. The three angles are required; the rest are optional and stay -1.
bool ResolveAngular() {
    if (g_ang.tried) return g_ang.ok;
    g_ang.tried = true;
    if (!Resolve()) return false;
    AngLayout a;
    a.tried = true;
    void* c = g_layout.coneSt;
    void* t = g_layout.twistSt;
    if (!MemberInChain(c, L"Swing1LimitDegrees", 4, a.swing1) || !MemberInChain(c, L"Swing2LimitDegrees", 4, a.swing2) ||
        !MemberInChain(t, L"TwistLimitDegrees", 4, a.twist)) {
        UE_LOGW("physics_asset: Swing1LimitDegrees/Swing2LimitDegrees/TwistLimitDegrees did not resolve as floats");
        return false;
    }
    MemberInChain(c, L"Swing1Motion", 1, a.swing1Motion);
    MemberInChain(c, L"Swing2Motion", 1, a.swing2Motion);
    MemberInChain(t, L"TwistMotion", 1, a.twistMotion);
    MemberInChain(c, L"Stiffness", 4, a.coneStiff);
    MemberInChain(c, L"Damping", 4, a.coneDamp);
    MemberInChain(t, L"Stiffness", 4, a.twistStiff);
    MemberInChain(t, L"Damping", 4, a.twistDamp);
    BoolInChain(c, L"bSoftConstraint", a.coneSoftByte, a.coneSoftMask);
    BoolInChain(t, L"bSoftConstraint", a.twistSoftByte, a.twistSoftMask);
    a.ok = true;
    g_ang = a;
    UE_LOGI("physics_asset: angular limits resolved: cone swing +%d/+%d (motions +%d/+%d, stiffness +%d, damping +%d, soft +%d), "
            "twist +%d (motion +%d, stiffness +%d, damping +%d, soft +%d); -1 is not reflected",
            a.swing1, a.swing2, a.swing1Motion, a.swing2Motion, a.coneStiff, a.coneDamp, a.coneSoftByte, a.twist,
            a.twistMotion, a.twistStiff, a.twistDamp, a.twistSoftByte);
    return true;
}

// The linear-limit members, found once. The three motions are required; the rest are optional and stay -1.
bool ResolveLinear() {
    if (g_lin.tried) return g_lin.ok;
    g_lin.tried = true;
    if (!Resolve()) return false;
    LinLayout k;
    k.tried = true;
    void* st = R::PropertyInnerStruct(g_layout.profSt, L"LinearLimit");
    if (!st || !Member(g_layout.profSt, L"ConstraintProfileProperties", L"LinearLimit", 0, k.linear)) {
        UE_LOGW("physics_asset: ProfileInstance.LinearLimit (%p) did not resolve", st);
        return false;
    }
    if (!MemberInChain(st, L"XMotion", 1, k.xMotion) || !MemberInChain(st, L"YMotion", 1, k.yMotion) ||
        !MemberInChain(st, L"ZMotion", 1, k.zMotion)) {
        UE_LOGW("physics_asset: LinearLimit XMotion/YMotion/ZMotion did not resolve as bytes");
        return false;
    }
    MemberInChain(st, L"Limit", 4, k.limit);
    MemberInChain(st, L"Stiffness", 4, k.stiff);
    MemberInChain(st, L"Damping", 4, k.damp);
    BoolInChain(st, L"bSoftConstraint", k.softByte, k.softMask);
    k.ok = true;
    g_lin = k;
    UE_LOGI("physics_asset: linear limit resolved: LinearLimit +%d, motions +%d/+%d/+%d, limit +%d, stiffness +%d, damping +%d, "
            "soft +%d; -1 is not reflected",
            k.linear, k.xMotion, k.yMotion, k.zMotion, k.limit, k.stiff, k.damp, k.softByte);
    return true;
}

// The projection members, found once; each is optional and stays -1 when not reflected.
bool ResolveProjection() {
    if (g_proj.tried) return g_proj.ok;
    g_proj.tried = true;
    if (!Resolve()) return false;
    ProjLayout p;
    p.tried = true;
    void* st = g_layout.profSt;
    MemberInChain(st, L"ProjectionLinearTolerance", 4, p.linTol);
    MemberInChain(st, L"ProjectionAngularTolerance", 4, p.angTol);
    MemberInChain(st, L"ProjectionLinearAlpha", 4, p.linAlpha);
    MemberInChain(st, L"ProjectionAngularAlpha", 4, p.angAlpha);
    BoolInChain(st, L"bEnableProjection", p.enableByte, p.enableMask);
    BoolInChain(st, L"bEnableSoftProjection", p.softByte, p.softMask);
    p.ok = p.linTol >= 0 || p.angTol >= 0 || p.enableByte >= 0;
    g_proj = p;
    UE_LOGI("physics_asset: projection resolved: tolerance +%d/+%d, alpha +%d/+%d, bEnableProjection +%d mask 0x%02X, "
            "bEnableSoftProjection +%d; -1 is not reflected", p.linTol, p.angTol, p.linAlpha, p.angAlpha, p.enableByte,
            p.enableMask, p.softByte);
    return p.ok;
}

// The body solver members, found once: both counts are required.
bool ResolveBodies() {
    if (g_body.tried) return g_body.ok;
    g_body.tried = true;
    void* assetCls = R::FindClass(L"PhysicsAsset");
    void* setupCls = R::FindClass(L"BodySetup");
    if (!assetCls || !setupCls) {
        UE_LOGW("physics_asset: class PhysicsAsset=%p BodySetup=%p did not resolve", assetCls, setupCls);
        return false;
    }
    BodyLayout b;
    b.tried = true;
    b.setups = R::FindPropertyOffset(assetCls, L"SkeletalBodySetups");
    b.defInst = R::FindPropertyOffset(setupCls, L"DefaultInstance");
    void* inst = R::PropertyInnerStruct(setupCls, L"DefaultInstance");
    if (b.setups < 0 || b.defInst < 0 || !inst || !MemberInChain(inst, L"PositionSolverIterationCount", 1, b.position) ||
        !MemberInChain(inst, L"VelocitySolverIterationCount", 1, b.velocity)) {
        UE_LOGW("physics_asset: SkeletalBodySetups=%d BodySetup.DefaultInstance=%d (struct %p) or its solver iteration counts did "
                "not resolve", b.setups, b.defInst, inst);
        return false;
    }
    b.ok = true;
    g_body = b;
    UE_LOGI("physics_asset: body solver resolved: SkeletalBodySetups +%d, DefaultInstance +%d, position count +%d, velocity count +%d",
            b.setups, b.defInst, b.position, b.velocity);
    return true;
}

// The constraint template at `index`: null when the asset is dead, the index is out of range or the element is dead.
uint8_t* TemplateAt(void* asset, int index) {
    if (!asset || index < 0 || !Resolve() || !R::IsLive(asset)) return nullptr;
    uint8_t* data = nullptr;
    int32_t num = 0;
    std::memcpy(&data, static_cast<uint8_t*>(asset) + g_layout.setupOff, sizeof(data));
    std::memcpy(&num, static_cast<uint8_t*>(asset) + g_layout.setupOff + sizeof(void*), sizeof(num));
    if (!data || index >= num) return nullptr;
    void* t = nullptr;
    std::memcpy(&t, data + static_cast<size_t>(index) * sizeof(void*), sizeof(t));
    return (t && R::IsLive(t)) ? static_cast<uint8_t*>(t) : nullptr;
}

uint8_t* InstanceAt(void* asset, int index) {
    uint8_t* t = TemplateAt(asset, index);
    return t ? t + g_layout.instOff : nullptr;
}

std::wstring NameAt(const uint8_t* p) {
    R::FName n;
    std::memcpy(&n, p, sizeof(n));
    return R::ToString(n);
}

FVector VecAt(const uint8_t* p) {
    FVector v;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

}  // namespace

int ConstraintCount(void* physicsAsset) {
    if (!physicsAsset || !Resolve() || !R::IsLive(physicsAsset)) return -1;
    int32_t num = 0;
    std::memcpy(&num, static_cast<uint8_t*>(physicsAsset) + g_layout.setupOff + sizeof(void*), sizeof(num));
    return num;
}

bool ReadConstraint(void* physicsAsset, int index, ConstraintInfo& out) {
    const uint8_t* inst = InstanceAt(physicsAsset, index);
    if (!inst) return false;
    const Layout& l = g_layout;
    out.child = NameAt(inst + l.bone1);
    out.parent = NameAt(inst + l.bone2);
    out.pos1 = VecAt(inst + l.pos1);
    out.pri1 = VecAt(inst + l.pri1);
    out.sec1 = VecAt(inst + l.sec1);
    out.pos2 = VecAt(inst + l.pos2);
    out.pri2 = VecAt(inst + l.pri2);
    out.sec2 = VecAt(inst + l.sec2);
    out.disableCollision = (inst[l.profile + l.disableByte] & l.disableMask) != 0;
    return true;
}

bool WritePos1(void* physicsAsset, int index, const FVector& pos1) {
    uint8_t* inst = InstanceAt(physicsAsset, index);
    if (!inst) return false;
    std::memcpy(inst + g_layout.pos1, &pos1, sizeof(pos1));
    return true;
}

bool WriteDisableCollision(void* physicsAsset, int index, bool disable) {
    uint8_t* inst = InstanceAt(physicsAsset, index);
    if (!inst) return false;
    uint8_t& b = inst[g_layout.profile + g_layout.disableByte];
    b = disable ? static_cast<uint8_t>(b | g_layout.disableMask) : static_cast<uint8_t>(b & ~g_layout.disableMask);
    return true;
}

bool ReadAngularLimits(void* physicsAsset, int index, AngularLimits& out) {
    const uint8_t* inst = InstanceAt(physicsAsset, index);
    if (!inst || !ResolveAngular()) return false;
    const AngLayout& a = g_ang;
    const uint8_t* cone = inst + g_layout.profile + g_layout.cone;
    const uint8_t* twist = inst + g_layout.profile + g_layout.twist;
    AngularLimits r;
    std::memcpy(&r.swing1, cone + a.swing1, sizeof(float));
    std::memcpy(&r.swing2, cone + a.swing2, sizeof(float));
    std::memcpy(&r.twist, twist + a.twist, sizeof(float));
    if (a.swing1Motion >= 0) r.swing1Motion = cone[a.swing1Motion];
    if (a.swing2Motion >= 0) r.swing2Motion = cone[a.swing2Motion];
    if (a.twistMotion >= 0) r.twistMotion = twist[a.twistMotion];
    if (a.coneStiff >= 0) std::memcpy(&r.coneStiffness, cone + a.coneStiff, sizeof(float));
    if (a.coneDamp >= 0) std::memcpy(&r.coneDamping, cone + a.coneDamp, sizeof(float));
    if (a.twistStiff >= 0) std::memcpy(&r.twistStiffness, twist + a.twistStiff, sizeof(float));
    if (a.twistDamp >= 0) std::memcpy(&r.twistDamping, twist + a.twistDamp, sizeof(float));
    if (a.coneSoftByte >= 0) r.coneSoft = (cone[a.coneSoftByte] & a.coneSoftMask) != 0 ? 1 : 0;
    if (a.twistSoftByte >= 0) r.twistSoft = (twist[a.twistSoftByte] & a.twistSoftMask) != 0 ? 1 : 0;
    out = r;
    return true;
}

bool WriteSwingTwistDegrees(void* physicsAsset, int index, float swing1, float swing2, float twist) {
    uint8_t* inst = InstanceAt(physicsAsset, index);
    if (!inst || !ResolveAngular()) return false;
    uint8_t* cone = inst + g_layout.profile + g_layout.cone;
    uint8_t* tw = inst + g_layout.profile + g_layout.twist;
    std::memcpy(cone + g_ang.swing1, &swing1, sizeof(float));
    std::memcpy(cone + g_ang.swing2, &swing2, sizeof(float));
    std::memcpy(tw + g_ang.twist, &twist, sizeof(float));
    return true;
}

bool WriteAngularMotions(void* physicsAsset, int index, int swing1Motion, int swing2Motion, int twistMotion) {
    uint8_t* inst = InstanceAt(physicsAsset, index);
    if (!inst || !ResolveAngular()) return false;
    const AngLayout& a = g_ang;
    if (a.swing1Motion < 0 || a.swing2Motion < 0 || a.twistMotion < 0) return false;
    uint8_t* cone = inst + g_layout.profile + g_layout.cone;
    uint8_t* tw = inst + g_layout.profile + g_layout.twist;
    cone[a.swing1Motion] = static_cast<uint8_t>(swing1Motion);
    cone[a.swing2Motion] = static_cast<uint8_t>(swing2Motion);
    tw[a.twistMotion] = static_cast<uint8_t>(twistMotion);
    return true;
}

bool WriteSoftFlags(void* physicsAsset, int index, bool soft) {
    uint8_t* inst = InstanceAt(physicsAsset, index);
    if (!inst || !ResolveAngular()) return false;
    const AngLayout& a = g_ang;
    if (a.coneSoftByte < 0 || a.twistSoftByte < 0) return false;
    uint8_t& c = inst[g_layout.profile + g_layout.cone + a.coneSoftByte];
    uint8_t& t = inst[g_layout.profile + g_layout.twist + a.twistSoftByte];
    c = soft ? static_cast<uint8_t>(c | a.coneSoftMask) : static_cast<uint8_t>(c & ~a.coneSoftMask);
    t = soft ? static_cast<uint8_t>(t | a.twistSoftMask) : static_cast<uint8_t>(t & ~a.twistSoftMask);
    return true;
}

bool ReadLinearLimits(void* physicsAsset, int index, LinearLimits& out) {
    const uint8_t* inst = InstanceAt(physicsAsset, index);
    if (!inst || !ResolveLinear()) return false;
    const LinLayout& k = g_lin;
    const uint8_t* lin = inst + g_layout.profile + k.linear;
    LinearLimits r;
    r.xMotion = lin[k.xMotion];
    r.yMotion = lin[k.yMotion];
    r.zMotion = lin[k.zMotion];
    if (k.limit >= 0) std::memcpy(&r.limit, lin + k.limit, sizeof(float));
    if (k.stiff >= 0) std::memcpy(&r.stiffness, lin + k.stiff, sizeof(float));
    if (k.damp >= 0) std::memcpy(&r.damping, lin + k.damp, sizeof(float));
    if (k.softByte >= 0) r.soft = (lin[k.softByte] & k.softMask) != 0 ? 1 : 0;
    out = r;
    return true;
}

bool WriteLinearMotions(void* physicsAsset, int index, int xMotion, int yMotion, int zMotion) {
    uint8_t* inst = InstanceAt(physicsAsset, index);
    if (!inst || !ResolveLinear()) return false;
    uint8_t* lin = inst + g_layout.profile + g_lin.linear;
    lin[g_lin.xMotion] = static_cast<uint8_t>(xMotion);
    lin[g_lin.yMotion] = static_cast<uint8_t>(yMotion);
    lin[g_lin.zMotion] = static_cast<uint8_t>(zMotion);
    return true;
}

bool ReadProjection(void* physicsAsset, int index, ProjectionSettings& out) {
    const uint8_t* inst = InstanceAt(physicsAsset, index);
    if (!inst || !ResolveProjection()) return false;
    const ProjLayout& p = g_proj;
    const uint8_t* prof = inst + g_layout.profile;
    ProjectionSettings r;
    if (p.linTol >= 0) std::memcpy(&r.linearTolerance, prof + p.linTol, sizeof(float));
    if (p.angTol >= 0) std::memcpy(&r.angularTolerance, prof + p.angTol, sizeof(float));
    if (p.linAlpha >= 0) std::memcpy(&r.linearAlpha, prof + p.linAlpha, sizeof(float));
    if (p.angAlpha >= 0) std::memcpy(&r.angularAlpha, prof + p.angAlpha, sizeof(float));
    if (p.enableByte >= 0) r.enabled = (prof[p.enableByte] & p.enableMask) != 0 ? 1 : 0;
    if (p.softByte >= 0) r.softEnabled = (prof[p.softByte] & p.softMask) != 0 ? 1 : 0;
    out = r;
    return true;
}

bool ReadBodySolverIterations(void* physicsAsset, BodySolverIterations& out) {
    if (!physicsAsset || !ResolveBodies() || !R::IsLive(physicsAsset)) return false;
    uint8_t* data = nullptr;
    int32_t num = 0;
    std::memcpy(&data, static_cast<uint8_t*>(physicsAsset) + g_body.setups, sizeof(data));
    std::memcpy(&num, static_cast<uint8_t*>(physicsAsset) + g_body.setups + sizeof(void*), sizeof(num));
    if (!data || num <= 0) return false;
    BodySolverIterations r;
    for (int32_t i = 0; i < num; ++i) {
        void* setup = nullptr;
        std::memcpy(&setup, data + static_cast<size_t>(i) * sizeof(void*), sizeof(setup));
        if (!setup || !R::IsLive(setup)) continue;
        const uint8_t* inst = static_cast<const uint8_t*>(setup) + g_body.defInst;
        const int pos = inst[g_body.position], vel = inst[g_body.velocity];
        if (r.bodies == 0 || pos < r.positionMin) r.positionMin = pos;
        if (r.bodies == 0 || pos > r.positionMax) r.positionMax = pos;
        if (r.bodies == 0 || vel < r.velocityMin) r.velocityMin = vel;
        if (r.bodies == 0 || vel > r.velocityMax) r.velocityMax = vel;
        ++r.bodies;
    }
    if (r.bodies == 0) return false;
    out = r;
    return true;
}

}  // namespace ue_wrap::engine::physics_asset
