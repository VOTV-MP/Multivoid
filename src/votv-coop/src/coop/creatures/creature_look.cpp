// coop/creatures/creature_look.cpp -- see creature_look.h.

#include "creature_look.h"

#include "coop/creatures/kerfur_held.h"  // Want: what a copy holds
#include "coop/dev/show_red.h"           // [dev] the drill's red arm
#include "coop/element/mirror_defer.h"   // the host's words about a copy
#include "coop/element/registry.h"       // EidForActor: a held object's id
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"

#include "ue_wrap/actors/prop_gather.h"
#include "ue_wrap/core/component_calls.h"
#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/engine_anim.h"
#include "ue_wrap/engine/engine_component.h"  // SetSkeletalMesh
#include "ue_wrap/engine/engine_timeline.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace coop::creature_look {
namespace {

namespace B = coop::npc_mirror_brain;
namespace R = ue_wrap::reflection;
namespace T = coop::creature_show_table;
namespace TL = ue_wrap::engine_timeline;

// Where a look's property sits, once per class and look.
struct LookAt {
    void* cls;
    const B::Look* look;
    int32_t offset;
    uint8_t mask;  // of a bool; 0 for another kind
};
std::vector<LookAt> g_lookAt;

// The object that holds the look's property: the creature, its mesh component, or that mesh's animation instance.
void* HolderOf(void* creature, const B::Look& look) {
    if (look.where == B::Look::Where::Actor) return creature;
    void* const mesh = ue_wrap::anim::CharacterMesh(creature);
    return look.where == B::Look::Where::Mesh ? mesh : ue_wrap::anim::RunningAnimInstance(mesh);
}

// Whether the look is one of the actor's own flags, which every actor has and the copy's join hide holds too.
bool ActorFlag(const B::Look& look) {
    return look.kind == B::Look::Kind::ActorHidden || look.kind == B::Look::Kind::ActorSolid;
}

// The look's property on `target`'s class; null when the class does not have it.
const LookAt* PlaceOf(void* target, const B::Look& look) {
    void* const cls = R::ClassOf(target);
    if (!cls) return nullptr;
    for (const LookAt& at : g_lookAt)
        if (at.cls == cls && at.look == &look) return at.offset < 0 ? nullptr : &at;
    LookAt at{cls, &look, -1, 0};
    if (look.kind == B::Look::Kind::Bool || ActorFlag(look)) {
        const wchar_t* const name = look.kind == B::Look::Kind::ActorHidden  ? L"bHidden"
                                    : look.kind == B::Look::Kind::ActorSolid ? L"bActorEnableCollision"
                                                                             : look.property;
        if (!R::FindBoolProperty(cls, name, at.offset, at.mask)) at.offset = -1;
    } else {
        at.offset = R::FindPropertyOffset(cls, look.property);
    }
    g_lookAt.push_back(at);
    return at.offset < 0 ? nullptr : &g_lookAt.back();
}

void* ObjectAt(void* target, int32_t offset) {
    return *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(target) + offset);
}

// The asset `value` put on the copy: nothing when it is there already. A mesh is worn through the engine, and the
// family's presentation is set up again for it, as a BeginPlay would not be: nothing it starts is started again.
bool WriteAsset(void* mirror, const B::Family& family, const B::Look& look, void* asset) {
    void* const target = HolderOf(mirror, look);
    const LookAt* const at = target && asset ? PlaceOf(target, look) : nullptr;
    if (!at) return false;
    if (ObjectAt(target, at->offset) == asset) return true;
    if (look.where != B::Look::Where::Mesh)
        return ue_wrap::field_io::WriteObjectProperty(target, look.property, asset);
    if (!ue_wrap::engine::SetSkeletalMesh(target, asset)) return false;
    return B::Present(family, mirror, /*adopted=*/true);
}

// The component (a mesh, an arrow, a timeline, a sound) the look's property names; null when the class has none.
void* ComponentOf(void* creature, const B::Look& look) {
    void* const target = HolderOf(creature, look);
    const LookAt* const at = target ? PlaceOf(target, look) : nullptr;
    return at ? ObjectAt(target, at->offset) : nullptr;
}

// Shown meshes no list_props row has: counted, each named once a world.
uint32_t g_noRow = 0;
std::vector<const void*> g_noRowSaid;

void NoteNoRow(void* mesh) {
    ++g_noRow;
    for (const void* said : g_noRowSaid)
        if (said == mesh) return;
    g_noRowSaid.push_back(mesh);
    UE_LOGW("creature_look: the shown mesh '%ls' is no list_props row's -- it is told as nothing (said once)",
            R::ToString(R::NameOf(mesh)).c_str());
}

// What a component shows: the hash of its mesh's row, 0 when it shows nothing or a mesh no row has.
bool ReadPropMesh(void* creature, const B::Look& look, int32_t& out) {
    void* const component = ComponentOf(creature, look);
    void* mesh = nullptr;
    bool visible = false;
    if (!ue_wrap::engine::ReadStaticMesh(component, mesh) || !ue_wrap::engine::ReadComponentVisible(component, visible))
        return false;
    uint32_t hash = 0;
    if (mesh && visible) {
        if (!ue_wrap::prop_gather::RowOfMesh(mesh, hash)) return false;
        if (hash == 0) NoteNoRow(mesh);
    }
    out = static_cast<int32_t>(hash);
    return true;
}

// The copy's component wears the mesh of the row the hash names; 0 shows nothing. A hash no row here has writes nothing.
bool WritePropMesh(void* mirror, const B::Look& look, uint32_t hash) {
    void* const component = ComponentOf(mirror, look);
    void* worn = nullptr;
    if (!ue_wrap::engine::ReadStaticMesh(component, worn)) return false;
    if (hash == 0) return ue_wrap::engine::SetComponentVisible(component, false, false);
    void* mesh = nullptr;
    if (!ue_wrap::prop_gather::MeshOfHash(hash, mesh) || !mesh) return false;
    if (worn != mesh && !ue_wrap::engine::SetStaticMesh(component, mesh)) return false;
    return ue_wrap::engine::SetComponentVisible(component, true, false);
}

// The copy's timeline set to the host's: one already running goes on by itself, so a look told again restarts nothing;
// a resting one is started and moved to the host's place, its update moving what it moves in this very call. The host's
// at rest ends one still running here, and one that never ran is not touched.
bool WriteTimeline(void* mirror, const B::Look& look, int32_t value) {
    void* const timeline = ComponentOf(mirror, look);
    TL::State state;
    if (!TL::Read(timeline, state)) return false;
    if (value >= 0) {
        if (state.playing) return true;
        const int32_t from = coop::dev::show_red::ClimbsFromZero() ? 0 : value;  // [dev] red climbzero
        return TL::PlayFromStart(timeline) &&
               TL::SetPlaybackPosition(timeline, static_cast<float>(from) / 1000.f, /*events=*/false, /*update=*/true);
    }
    if (!state.playing) return true;
    float seconds = 0.f;
    return TL::Length(timeline, seconds) && TL::SetPlaybackPosition(timeline, seconds, false, true) &&
           TL::Stop(timeline);
}

constexpr float kAimStep = 4.f;
constexpr int32_t kAimYaws = 90, kAimPitches = 46;
static_assert(kAimYaws * kAimPitches - 1 == B::kAimMax);

bool ReadAim(void* creature, const B::Look& look, int32_t& out) {
    ue_wrap::FRotator turn;
    if (!ue_wrap::engine::TryGetComponentRelativeRotation(ComponentOf(creature, look), turn) ||
        !std::isfinite(turn.Pitch) || !std::isfinite(turn.Yaw))
        return false;
    out = AimValue(turn.Pitch, turn.Yaw);
    return true;
}

bool WriteAim(void* mirror, const B::Look& look, int32_t value) {
    void* const component = ComponentOf(mirror, look);
    ue_wrap::FRotator turn;
    AimTurn(value, turn.Pitch, turn.Yaw);
    return component && ue_wrap::engine::SetComponentRelativeRotation(component, turn);
}

bool ReadFade(void* creature, const B::Look& look, int32_t& out) {
    TL::State state;
    if (!TL::Read(ComponentOf(creature, look), state)) return false;
    out = !state.reverse && state.position > 0.f ? 1 : 0;
    return true;
}

// The copy's timeline turned the way the host's heads, from where it stands: nothing when it heads that way already.
bool WriteFade(void* mirror, const B::Look& look, bool on) {
    void* const timeline = ComponentOf(mirror, look);
    TL::State state;
    if (!TL::Read(timeline, state)) return false;
    if (on == (!state.reverse && (state.playing || state.position > 0.f))) return true;
    return on ? TL::Play(timeline) : TL::Reverse(timeline);
}

bool ReadPitch(void* creature, const B::Look& look, int32_t& out) {
    float pitch = 0.f;
    if (!ue_wrap::component_calls::ReadPitchMultiplier(ComponentOf(creature, look), pitch) || !std::isfinite(pitch))
        return false;
    out = static_cast<int32_t>(std::clamp(std::round(pitch * 10.f), static_cast<float>(look.min),
                                          static_cast<float>(look.max)));
    return true;
}

// The steps of a Hue look's three parts.
constexpr uint32_t kHueSteps = 4095, kShadeSteps = 1023;

uint32_t HueStep(float part, float top, uint32_t steps) {
    return static_cast<uint32_t>(std::lround(std::clamp(part, 0.f, top) / top * static_cast<float>(steps)));
}

bool ReadHue(void* creature, const B::Look& look, int32_t& out) {
    void* const target = HolderOf(creature, look);
    const LookAt* const at = target ? PlaceOf(target, look) : nullptr;
    if (!at) return false;
    ue_wrap::FVector hsv;
    std::memcpy(&hsv, static_cast<const uint8_t*>(target) + at->offset, sizeof(hsv));
    return HueValue(hsv.X, hsv.Y, hsv.Z, out);
}

bool WriteHue(void* mirror, const B::Look& look, int32_t value) {
    ue_wrap::FVector hsv;
    HueParts(value, hsv.X, hsv.Y, hsv.Z);
    void* const target = HolderOf(mirror, look);
    return target && ue_wrap::field_io::WriteVectorProperty(target, look.property, hsv);
}

// The element id of what the property holds, 0 for nothing; false for a held object that has no id yet, which is read
// again at the next run.
bool ReadHeld(void* creature, const B::Look& look, int32_t& out) {
    void* const target = HolderOf(creature, look);
    const LookAt* const at = target ? PlaceOf(target, look) : nullptr;
    if (!at) return false;
    void* const held = ObjectAt(target, at->offset);
    if (!held || !R::IsLive(held)) {
        out = 0;
        return true;
    }
    const coop::element::ElementId eid = coop::element::Registry::Get().EidForActor(held);
    if (eid == coop::element::kInvalidId) return false;
    out = static_cast<int32_t>(eid);
    return true;
}

// The slot of the player whose body `body` is here, -1 for no body and for one that is no player's.
int32_t SlotOfBody(void* body) {
    auto& players = coop::players::Registry::Get();
    if (!body) return -1;
    if (players.IsLocal(body)) return players.LocalPeerId();
    return players.IsPuppet(body) ? players.PeerIdOfActor(body) : -1;
}

// The body of the player of `slot` here; null for -1 and for one with no body yet.
void* BodyOfSlot(int32_t slot) {
    auto& players = coop::players::Registry::Get();
    if (slot < 0) return nullptr;
    if (slot == players.LocalPeerId()) return players.Local();
    coop::RemotePlayer* const puppet = players.Puppet(static_cast<uint8_t>(slot));
    return puppet && puppet->valid() ? puppet->GetActor() : nullptr;
}

}  // namespace

bool HueValue(float hue, float saturation, float value, int32_t& out) {
    if (!std::isfinite(hue) || !std::isfinite(saturation) || !std::isfinite(value)) return false;
    out = static_cast<int32_t>((HueStep(hue, 360.f, kHueSteps) << 20) | (HueStep(saturation, 1.f, kShadeSteps) << 10) |
                               HueStep(value, 1.f, kShadeSteps));
    return true;
}

void HueParts(int32_t packed, float& hue, float& saturation, float& value) {
    const uint32_t bits = static_cast<uint32_t>(packed);
    hue = static_cast<float>(bits >> 20) * 360.f / static_cast<float>(kHueSteps);
    saturation = static_cast<float>((bits >> 10) & kShadeSteps) / static_cast<float>(kShadeSteps);
    value = static_cast<float>(bits & kShadeSteps) / static_cast<float>(kShadeSteps);
}

int32_t AimValue(float pitch, float yaw) {
    const int32_t turns = static_cast<int32_t>(std::lround(yaw / kAimStep)) % kAimYaws;
    const int32_t rise =
        std::clamp(static_cast<int32_t>(std::lround((pitch + 90.f) / kAimStep)), 0, kAimPitches - 1);
    return (turns + kAimYaws) % kAimYaws + kAimYaws * rise;
}

void AimTurn(int32_t value, float& pitch, float& yaw) {
    yaw = static_cast<float>(value % kAimYaws) * kAimStep;
    pitch = static_cast<float>(value / kAimYaws) * kAimStep - 90.f;
}

bool Read(void* creature, const B::Look& look, const T::Lists* lists, int32_t& out) {
    if (look.kind == B::Look::Kind::PropMesh) return ReadPropMesh(creature, look, out);
    if (look.kind == B::Look::Kind::Aim) return ReadAim(creature, look, out);
    if (look.kind == B::Look::Kind::Fade) return ReadFade(creature, look, out);
    if (look.kind == B::Look::Kind::Pitch) return ReadPitch(creature, look, out);
    if (look.kind == B::Look::Kind::Hue) return ReadHue(creature, look, out);
    if (look.kind == B::Look::Kind::Held) return ReadHeld(creature, look, out);
    void* const target = ActorFlag(look) ? creature : HolderOf(creature, look);
    const LookAt* const at = target ? PlaceOf(target, look) : nullptr;
    if (!at) return false;
    const uint8_t* const value = static_cast<uint8_t*>(target) + at->offset;
    if (look.kind == B::Look::Kind::Int) {
        std::memcpy(&out, value, sizeof(out));
    } else if (look.kind == B::Look::Kind::Float) {
        float number = 0.f;
        std::memcpy(&number, value, sizeof(number));
        if (!std::isfinite(number)) return false;
        // Held inside the row's range and not refused: a hit can take an armour below zero, and that says it is gone.
        out = static_cast<int32_t>(
            std::clamp(std::ceil(number), static_cast<float>(look.min), static_cast<float>(look.max)));
    } else if (look.kind == B::Look::Kind::Asset) {
        const int index = lists ? T::AssetIndex(*lists, ObjectAt(target, at->offset)) : -1;
        if (index < 0 || lists->assets[index].kind != look.asset) return false;
        out = index;
    } else if (look.kind == B::Look::Kind::Player) {
        out = SlotOfBody(ObjectAt(target, at->offset));
    } else if (look.kind == B::Look::Kind::Timeline) {
        TL::State state;
        if (!TL::Read(ObjectAt(target, at->offset), state) || !std::isfinite(state.position)) return false;
        out = state.playing
                  ? std::clamp(static_cast<int32_t>(std::lround(state.position * 1000.f)), 0, look.max)
                  : -1;
    } else {
        out = (*value & at->mask) != 0 ? 1 : 0;
    }
    return true;
}

bool Write(void* mirror, uint32_t eid, const B::Family& family, const B::Look& look, int32_t value, void* asset) {
    int32_t was = 0;
    const bool had = look.shown && Read(mirror, look, nullptr, was);
    if (look.kind == B::Look::Kind::PropMesh) {
        if (!WritePropMesh(mirror, look, static_cast<uint32_t>(value))) return false;
    } else if (look.kind == B::Look::Kind::ActorHidden) {
        coop::mirror_defer::SetHostHidden(eid, mirror, value != 0);
    } else if (look.kind == B::Look::Kind::ActorSolid) {
        coop::mirror_defer::SetHostSolid(eid, mirror, value != 0);
    } else if (look.kind == B::Look::Kind::Asset) {
        if (!WriteAsset(mirror, family, look, asset)) return false;
    } else if (look.kind == B::Look::Kind::Timeline) {
        if (!WriteTimeline(mirror, look, value)) return false;
    } else if (look.kind == B::Look::Kind::Aim) {
        if (!WriteAim(mirror, look, value)) return false;
    } else if (look.kind == B::Look::Kind::Fade) {
        if (!WriteFade(mirror, look, value != 0)) return false;
    } else if (look.kind == B::Look::Kind::Hue) {
        if (!WriteHue(mirror, look, value)) return false;
    } else if (look.kind == B::Look::Kind::Held) {
        coop::kerfur_held::Want(mirror, eid, static_cast<uint32_t>(value));  // shown now, or at the prop's bind
    } else if (look.kind == B::Look::Kind::Pitch) {
        if (!ue_wrap::component_calls::SetPitchMultiplier(ComponentOf(mirror, look),
                                                          static_cast<float>(value) / 10.f))
            return false;
    } else {
        void* const target = HolderOf(mirror, look);
        namespace F = ue_wrap::field_io;
        const bool written =
            target && (look.kind == B::Look::Kind::Bool    ? F::WriteBoolProperty(target, look.property, value != 0)
                       : look.kind == B::Look::Kind::Float ? F::WriteFloatProperty(target, look.property,
                                                                                   static_cast<float>(value))
                       : look.kind == B::Look::Kind::Player
                           ? F::WriteObjectProperty(target, look.property, BodyOfSlot(value))
                                                           : F::WriteIntProperty(target, look.property, value));
        if (!written) return false;
    }
    if (look.after && !ue_wrap::component_calls::CallParamlessNamed(mirror, look.after)) return false;
    if (look.shown && (!had || !Same(look.kind, was, value))) look.shown(mirror, value);
    return true;
}

bool Same(B::Look::Kind kind, int32_t a, int32_t b) {
    if (kind == B::Look::Kind::Timeline) return (a < 0) == (b < 0);
    // A roll's pitch follows its speed: a tenth is no news, or each run-up would be ten messages.
    if (kind == B::Look::Kind::Pitch) return std::abs(a - b) < 2;
    return a == b;
}

int32_t AgedPlace(int32_t value, uint64_t waitedMs, int32_t lengthMs) {
    if (value < 0) return -1;
    const uint64_t at = static_cast<uint64_t>(value) + waitedMs;
    if (lengthMs > 0 && at >= static_cast<uint64_t>(lengthMs)) return -1;
    return static_cast<int32_t>(std::min<uint64_t>(at, B::kTimelineMaxMs));
}

int32_t LengthMs(void* creature, const B::Look& look) {
    float seconds = 0.f;
    if (!TL::Length(ComponentOf(creature, look), seconds) || !std::isfinite(seconds) || !(seconds > 0.f)) return 0;
    return static_cast<int32_t>(std::min(std::lround(seconds * 1000.f), static_cast<long>(B::kTimelineMaxMs)));
}

void Forget() {
    g_lookAt.clear();
    if (g_noRow) UE_LOGW("creature_look: %u reads showed a mesh no list_props row has", g_noRow);
    g_noRow = 0;
    g_noRowSaid.clear();
}

}  // namespace coop::creature_look
