// coop/dev/kerfur_colour_drill_read.cpp -- see coop/dev/kerfur_colour_drill_detail.h: what the drill compares of a
// kerfur and of its box, on either peer, and the two packings its words carry.

#include "kerfur_colour_drill_detail.h"  // co-located private header (src tree, not include/)

#include "../creatures/creature_look.h"  // HueValue, the colour's packing

#include "ue_wrap/actors/floppy_disc.h"
#include "ue_wrap/actors/kerfur.h"
#include "ue_wrap/actors/kerfus.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_anim.h"    // CharacterMesh
#include "ue_wrap/engine/engine_attach.h"  // GetAttachParentActor
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace coop::dev::kerfur_colour_drill::detail {
namespace {

namespace R = ue_wrap::reflection;
namespace E = ue_wrap::engine;

constexpr int32_t kPaintStep = 5;  // of 255: the paint's two packing steps and its own
constexpr uint32_t kNoFace = 255;

// The object's mesh material 0, or null.
void* MaterialOf(void* mesh) {
    void* const fn = mesh ? R::FindDispatchFunctionCached(R::ClassOf(mesh), L"GetMaterial") : nullptr;
    ue_wrap::ParamFrame f(fn);
    if (!fn || !f.valid() || !f.Set<int32_t>(L"ElementIndex", 0) || !ue_wrap::Call(mesh, f)) return nullptr;
    void* const material = f.Get<void*>(L"ReturnValue");
    return material && R::IsLive(material) ? material : nullptr;
}

// The `color` the material holds; false where it is no dynamic instance.
bool PaintOf(void* material, ue_wrap::FLinearColor& out) {
    void* mid = R::FindClass(L"MaterialInstanceDynamic");
    if (!material || !mid || !R::IsDescendantOfAny(R::ClassOf(material), &mid, 1)) return false;
    return E::GetVectorParameterValue(material, L"color", out);
}

// The sentient glow: the texture makeSentient puts under `ag`, on the material the mesh draws with.
bool GlowOf(void* creature) {
    void* const material = MaterialOf(ObjectField(creature, L"Mesh"));
    void* mid = R::FindClass(L"MaterialInstanceDynamic");
    if (!material || !mid || !R::IsDescendantOfAny(R::ClassOf(material), &mid, 1)) return false;
    void* const texture = E::GetTextureParameterValue(material, ue_wrap::fname_utils::StringToFName(L"ag"));
    return texture && R::NameEquals(R::NameOf(texture), L"tex_kerfurOmega256_glow1");
}

bool FlagOf(void* object, const wchar_t* name, bool& on) {
    int32_t off = -1;
    uint8_t mask = 0;
    if (!object || !R::FindBoolProperty(R::ClassOf(object), name, off, mask) || off < 0) return false;
    on = (static_cast<const uint8_t*>(object)[off] & mask) != 0;
    return true;
}

bool IntOf(void* object, const wchar_t* name, int32_t& out) {
    const int32_t off = object ? R::FindPropertyOffset(R::ClassOf(object), name) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(object) + off, sizeof(out));
    return true;
}

}  // namespace

bool ReadPaint(void* actor, ue_wrap::FLinearColor& paint) {
    if (!actor) return false;
    const wchar_t* const mesh = ue_wrap::kerfur::IsKerfurActor(actor) ? L"Mesh"
                                : ue_wrap::kerfus::IsKerfus(actor)    ? L"SkeletalMesh"
                                                                      : L"StaticMesh";
    return PaintOf(MaterialOf(ObjectField(actor, mesh)), paint);
}

bool ReadColour(void* actor, uint32_t& hsv, ue_wrap::FLinearColor& paint) {
    const int32_t off = actor ? R::FindPropertyOffset(R::ClassOf(actor), L"hsv") : -1;
    if (off < 0) return false;
    ue_wrap::FVector v{};
    std::memcpy(&v, static_cast<const uint8_t*>(actor) + off, sizeof(v));
    int32_t packed = 0;
    if (!coop::creature_look::HueValue(v.X, v.Y, v.Z, packed) || !ReadPaint(actor, paint)) return false;
    hsv = static_cast<uint32_t>(packed);
    return true;
}

uint32_t PackPaint(const ue_wrap::FLinearColor& colour) {
    const auto part = [](float v) { return static_cast<uint32_t>(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f); };
    return (part(colour.R) << 16) | (part(colour.G) << 8) | part(colour.B);
}

bool SameColour(uint32_t hsvA, uint32_t paintA, uint32_t hsvB, uint32_t paintB) {
    const auto near = [](uint32_t a, uint32_t b, int32_t step) {
        return std::abs(static_cast<int32_t>(a) - static_cast<int32_t>(b)) <= step;
    };
    // Hue 12 bits, which turns round; saturation and value 10 bits each.
    const uint32_t hueA = hsvA >> 20, hueB = hsvB >> 20;
    const uint32_t hueApart = hueA > hueB ? hueA - hueB : hueB - hueA;
    return (hueApart <= 1 || hueApart >= 4095) && near((hsvA >> 10) & 1023, (hsvB >> 10) & 1023, 1) &&
           near(hsvA & 1023, hsvB & 1023, 1) && near(paintA >> 16, paintB >> 16, kPaintStep) &&
           near((paintA >> 8) & 255, (paintB >> 8) & 255, kPaintStep) && near(paintA & 255, paintB & 255, kPaintStep);
}

bool ReadLooks(void* creature, uint32_t& looks) {
    bool sentient = false, spooky = false, meshShown = false, camera = false;
    int32_t type = 0, faceType = static_cast<int32_t>(kNoFace);
    if (!FlagOf(creature, L"sentient", sentient) || !FlagOf(creature, L"isSpooky", spooky) ||
        !IntOf(creature, L"type", type) || !E::ReadComponentVisible(ObjectField(creature, L"StaticMesh1"), meshShown))
        return false;
    if (void* const face = ObjectField(creature, L"face"); face && !IntOf(face, L"type", faceType)) return false;
    void* const eye = ObjectField(creature, L"camera");
    if (eye && !FlagOf(eye, L"active", camera)) return false;
    looks = (sentient ? kSentientBit : 0) | (spooky ? kSpookyBit : 0) |
            (ue_wrap::kerfur::ReadKill(creature) ? kKillBit : 0) | (meshShown ? kKillMeshBit : 0) |
            (GlowOf(creature) ? kGlowBit : 0) | (camera ? kCameraBit : 0) | ((static_cast<uint32_t>(type) & 255) << 8) |
            ((static_cast<uint32_t>(faceType) & 255) << 16);
    return true;
}

std::string ColourText(uint32_t hsv, uint32_t paint) {
    float h = 0.f, s = 0.f, v = 0.f;
    coop::creature_look::HueParts(static_cast<int32_t>(hsv), h, s, v);
    char buf[80];
    std::snprintf(buf, sizeof(buf), "hsv %.1f,%.2f,%.2f paint %.2f,%.2f,%.2f", static_cast<double>(h),
                  static_cast<double>(s), static_cast<double>(v), ((paint >> 16) & 255) / 255.0,
                  ((paint >> 8) & 255) / 255.0, (paint & 255) / 255.0);
    return buf;
}

bool IsMarked(void* disc) {
    namespace FD = ue_wrap::floppy_disc;
    FD::DiscContent content;
    return disc && FD::EnsureResolved() && FD::ReadDiscContent(disc, content) &&
           std::find(content.data.begin(), content.data.end(), kMark) != content.data.end();
}

bool OnPlayer(void* actor) {
    void* parent = nullptr;
    return E::GetAttachParentActor(actor, parent) && parent && R::ClassNameOf(parent).rfind(L"mainPlayer", 0) == 0;
}

std::vector<void*> NewLoose(const wchar_t* className, const std::vector<void*>& before) {
    std::vector<void*> out;
    for (void* obj : Live(className))
        if (std::find(before.begin(), before.end(), obj) == before.end() && !OnPlayer(obj)) out.push_back(obj);
    return out;
}

float Apart(const ue_wrap::FVector& a, const ue_wrap::FVector& b) {
    const float x = a.X - b.X, y = a.Y - b.Y, z = a.Z - b.Z;
    return std::sqrt(x * x + y * y + z * z);
}

bool OffsetInKerfur(void* kerfur, void* prop, ue_wrap::FVector& off) {
    void* const mesh = ue_wrap::anim::CharacterMesh(kerfur);
    ue_wrap::FVector from{}, at{};
    ue_wrap::FRotator turn{};
    if (!mesh || !E::TryGetActorLocation(kerfur, from) || !E::TryGetActorLocation(prop, at) ||
        !E::TryGetComponentWorldRotation(mesh, turn))
        return false;
    const float yaw = turn.Yaw * 0.01745329252f, c = std::cos(yaw), s = std::sin(yaw);
    const float x = at.X - from.X, y = at.Y - from.Y;
    off = {x * c + y * s, y * c - x * s, at.Z - from.Z};
    return true;
}

std::string LooksText(uint32_t looks) {
    const auto bit = [looks](uint32_t b) { return (looks & b) ? 1 : 0; };
    char buf[120];
    std::snprintf(buf, sizeof(buf), "sentient %d spooky %d kill %d killMesh %d glow %d camera %d type %u face %u",
                  bit(kSentientBit), bit(kSpookyBit), bit(kKillBit), bit(kKillMeshBit), bit(kGlowBit),
                  bit(kCameraBit), static_cast<unsigned>((looks >> 8) & 255),
                  static_cast<unsigned>((looks >> 16) & 255));
    return buf;
}

}  // namespace coop::dev::kerfur_colour_drill::detail
