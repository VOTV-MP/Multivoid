// coop/props/prop_act_gaze.cpp -- where a gray's figure looks is one place for every player (family 65 of prop_act's registry,
// state kind 65, a state no peer asks for).
//
// 0.9.0n prop_grayFigure_C's tick, unseen for 30 seconds, rolls one in ten each ten seconds to move its `Billboard` to player 0's
// camera, and each tick gives the billboard's place to its head's animation (`anim`'s `lookat`). Each peer rolled its own and looked at its
// own player, so two who met at one figure saw two faces. Now a client's shared copy does not roll: the host's rolls, for the
// player nearest the figure and only while no client looks at it either (coop/player/client_sight), and the billboard's place on
// the figure is the state every copy and every joiner takes: it hangs on the figure and goes where the figure goes, so a place in
// the world would be wrong once a copy settled. A figure in a player's own hand is its own. Game thread.

#include "prop_act_kit.h"  // co-located private header

#include "coop/creatures/serve_near.h"
#include "coop/element/element.h"
#include "coop/net/protocol.h"
#include "coop/player/client_sight.h"
#include "coop/props/prop_act_families.h"
#include "coop/props/prop_act_state.h"

#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/facts/function_row.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>

namespace coop::prop_act_gaze {
namespace {

namespace E  = ue_wrap::engine;
namespace EL = coop::element;
namespace K  = coop::prop_act_kit;
namespace N  = coop::net;
namespace PF = coop::prop_act_families;
namespace R  = ue_wrap::reflection;
namespace SP = coop::served_player;
namespace sg = ue_wrap::script_gate;
using ue_wrap::FVector;

UE_FACT_FN(kRowTick, "prop_act_gaze", L"prop_grayFigure_C", L"ReceiveTick", Declared);
constexpr int kTagTick = 0x50475A00;   // "PGZ"
constexpr uint8_t kStateKind = 65;
constexpr const wchar_t* kClasses[] = {L"prop_grayFigure_C", nullptr};
constexpr const char* kDead = "each player's copy of a gray's figure turns its head to a place of its own";
constexpr float kSightCm = 5000.f;

// What the tick does before its roll: the head looks at the billboard. False until the figure's BeginPlay made `anim`.
bool HeadToBoard(void* prop) {
    static R::InstanceOffset s_anim(L"anim");
    static R::InstanceOffset s_lookat(L"lookat");
    FVector to{};
    void* const board = K::Comp(prop, L"Billboard");
    const int32_t animOff = s_anim.Of(prop);
    void* const anim = animOff >= 0 ? *reinterpret_cast<void* const*>(static_cast<const uint8_t*>(prop) + animOff) : nullptr;
    const int32_t off = anim && R::IsLive(anim) ? s_lookat.Of(anim) : -1;
    if (off < 0 || !board || !E::TryGetComponentLocation(board, to)) return false;
    std::memcpy(static_cast<uint8_t*>(anim) + off, &to, sizeof(float) * 3);
    return true;
}

sg::Verdict PreTick(const sg::Call& c) {
    if (!c.object) return sg::Verdict::Run;
    EL::ElementId eid = EL::kInvalidId;
    if (K::IsClient()) {
        if (!PF::SharedTarget(c.object, EL::ElementType::Prop, eid)) return sg::Verdict::Run;
        HeadToBoard(c.object);
        return sg::Verdict::Cancel;
    }
    FVector at{};
    if (!K::IsHost() || !E::TryGetActorLocation(c.object, at)) return sg::Verdict::Run;
    if (coop::client_sight::AnyLooksAt(at, kSightCm)) return sg::Verdict::Cancel;   // the head keeps the place it was given
    SP::ServeNearest(c.object, at, SP::kPlayerCamera);   // each tick anew: the figure may have been carried
    return sg::Verdict::Run;
}

void PostTick(const sg::Call& c) {
    if (c.object && K::IsHost()) coop::prop_act_state::Changed(c.object);   // told when the place moved
}

bool Read(void* prop, uint8_t* buf, uint8_t& len) {
    void* const board = K::Comp(prop, L"Billboard");
    if (!board) return false;
    const FVector to = E::GetComponentRelativeLocation(board);
    // Whole centimetres: a figure at rest tells nothing.
    const float place[3] = {std::round(to.X), std::round(to.Y), std::round(to.Z)};
    std::memcpy(buf, place, sizeof(place));
    len = sizeof(place);
    return true;
}

bool Valid(const uint8_t* buf, uint8_t len) {
    float place[3];
    if (len != sizeof(place)) return false;
    std::memcpy(place, buf, sizeof(place));
    for (const float f : place)
        if (!std::isfinite(f) || std::fabs(f) > N::kMaxCoord) return false;
    return true;
}

// CLIENT: the billboard is put where the host's hangs; the copy's next tick turns the head.
bool Write(void* prop, const uint8_t* buf, uint8_t len, bool) {
    if (!Valid(buf, len)) return false;
    FVector to{};
    std::memcpy(&to, buf, sizeof(float) * 3);
    void* const board = K::Comp(prop, L"Billboard");
    return board && E::SetComponentRelativeLocation(board, to);
}

const PF::WatchDef kWatches[] = {{kRowTick, kTagTick, &PreTick, "gray's figure", kDead, &PostTick}};
const PF::Family kFamily = {
    .id = static_cast<uint8_t>(N::PropActFamily::Gaze),
    .name = "gaze",
    .target = EL::ElementType::Prop,
    .apply = PF::Apply::None,
    .watches = kWatches,
    .watchCount = std::size(kWatches),
    .stateKind = kStateKind,
    .stateClasses = kClasses,
    .read = &Read,
    .write = &Write,
    .valid = &Valid,
};
const PF::Registrar kRegister(kFamily);

}  // namespace
}  // namespace coop::prop_act_gaze
