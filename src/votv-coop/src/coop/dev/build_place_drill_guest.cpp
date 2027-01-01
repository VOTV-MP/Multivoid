// coop/dev/build_place_drill_guest.cpp -- the build place drill on the guest: its own tools held and pressed as a player
// presses them; see coop/dev/build_place_drill.h. An answer begins with ok, FAIL or INVALID.

#include "build_place_drill_detail.h"

#include "drive_drill_verbs.h"

#include "coop/building/build_place.h"
#include "coop/building/building_enrol.h"
#include "coop/building/building_state.h"  // SameClassName
#include "coop/dev/director/aimed_grab.h"
#include "coop/dev/director/input_stub.h"
#include "coop/dev/drill_hand.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/props/prop_act_request.h"
#include "coop/props/prop_syncer.h"
#include "harness/session_runtime.h"
#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/call.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"  // IsActorRootSimulatingPhysics
#include "ue_wrap/engine/engine_component.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/hit_result.h"
#include "ue_wrap/world/economy.h"
#include "ue_wrap/world/game_rules.h"
#include "ue_wrap/world/world_singleton.h"
#include "ue_wrap/world/votv_lib.h"

#include <cstring>
#include <optional>
#include <sstream>

namespace coop::dev::build_place_drill::detail {

namespace RD = coop::dev::roll_drill::detail;
namespace TU = coop::dev::drill_turns;
namespace R  = ue_wrap::reflection;
namespace E  = ue_wrap::engine;
namespace N  = coop::net;
namespace OI = ue_wrap::object_index;
using RD::Bad;
using RD::Ok;
using ue_wrap::FVector;

namespace {

void Collect(void* ctx, void* actor, void*) { static_cast<std::vector<void*>*>(ctx)->push_back(actor); }

bool NailItem(void* cls, void*) {
    void* const base = OI::ClassByName(L"prop_nail_C");
    return base && R::IsDescendantOfAny(cls, &base, 1);
}

void* Component(void* obj, const wchar_t* name) {
    const int32_t off = obj ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    void* c = nullptr;
    if (off >= 0) std::memcpy(&c, static_cast<const uint8_t*>(obj) + off, sizeof(c));
    return c && R::IsLive(c) ? c : nullptr;
}

bool Fire(bool down) {
    static coop::director::InputStub press{L"InpActEvt_fire_K2Node_InputActionEvent_58"};
    static coop::director::InputStub release{L"InpActEvt_fire_K2Node_InputActionEvent_59"};
    void* const player = RD::LocalPlayer();
    return player && coop::director::PressInputEvent(player, down ? press : release);
}

bool Running(bool on) {
    void* const player = RD::LocalPlayer();
    int32_t off = -1;
    uint8_t mask = 0;
    if (!player || !R::FindBoolProperty(R::ClassOf(player), L"input_run", off, mask) || off < 0) return false;
    uint8_t& b = static_cast<uint8_t*>(player)[off];
    b = on ? static_cast<uint8_t>(b | mask) : static_cast<uint8_t>(b & ~mask);
    return true;
}

// The tool of class `cls` in the hand, by the item row its class names; a wallfixer is filled with concrete.
std::string Tool(const std::string& cls) {
    const std::wstring wcls(cls.begin(), cls.end());
    std::wstring row;
    // The last tool is put away first, as the game's own swap does: its end wipes the hand's record and its swing.
    RD::GuestRun(0, "empty");
    if (!TU::Poll("the last tool put away", RD::kStepS, [] { return RD::Hands().holdingActor == nullptr; }))
        return Bad("the hand never let the last tool go");
    RD::Settle();
    TU::OnGT([&] {
        void* const c = OI::ClassByName(wcls.c_str());
        void* const made = c ? R::DefaultObjectOf(c) : nullptr;
        const int32_t off = made ? R::FindPropertyOffset(c, L"name") : -1;
        if (off >= 0) row = R::ToString(*reinterpret_cast<const R::FName*>(static_cast<const uint8_t*>(made) + off));
        if (!row.empty() && row != L"None") coop::dev::drill_hand::TakeIntoHandNow(row.c_str(), wcls.c_str());
    });
    if (!TU::Poll("the tool in the hand", RD::kStepS, [&] { return coop::building_state::SameClassName(RD::ClassOf(RD::Hands().holdingActor), wcls.c_str()); }))
        return Bad("the hand never held " + cls + ", by the row '" + std::string(row.begin(), row.end()) + "'");
    if (cls == "prop_wallfixer_C") TU::OnGT([&] {
        void* const tool = RD::Hands().holdingActor;
        const int32_t off = tool ? R::FindPropertyOffset(R::ClassOf(tool), L"concrete") : -1;
        const int32_t five = 5;
        if (off >= 0) std::memcpy(static_cast<uint8_t*>(tool) + off, &five, sizeof(five));
    });
    RD::Settle();
    return Ok();
}

std::string Aim(const char* words) { return RD::GuestRun(0, std::string("aim ") + words); }

// The held builder's drag from one point of the floor to a nearer one; the answer is where its preview stood at the release.
std::string Wall() {
    std::string aimed = Aim("floor 110");
    if (aimed.compare(0, 2, "ok") != 0) return aimed;
    bool pressed = false;
    TU::OnGT([&] { pressed = Fire(true); });
    aimed = Aim("floor 70");
    if (aimed.compare(0, 2, "ok") != 0) return aimed;
    RD::Settle();
    FVector at{}, scale{};
    bool read = false, released = false;
    TU::OnGT([&] {
        void* const rot = Component(RD::Hands().holdingActor, L"rot");
        read = rot && E::TryGetComponentLocation(rot, at) && E::TryGetComponentWorldScale(rot, scale);
        released = Fire(false);
    });
    if (!pressed || !read || !released) return Bad("the builder's press, preview or release did not run");
    return Ok(RD::Vec(at) + " " + RD::Vec(scale));
}

// A press at a standing piece: the wallfixer's at what the player's look strikes, the builder's (`running`) at what its own
// trace over standing and moving things meets.
std::string PressAt(uint32_t eid, bool running) {
    if (!TU::Poll("the host's wall here", RD::kStepS, [&] { return RD::PieceActor(eid) != nullptr; }))
        return Bad("the wall never reached this world");
    RD::Settle();
    FVector at{};
    std::string met = "nothing";
    if (!TU::Poll("the look on the wall", 30, [&] {
            void* const wall = RD::PieceActor(eid);
            FVector cam{};
            if (!wall || !E::TryGetActorLocation(wall, at)) return false;
            if (running) at.Z += 2.f;   // the thin wall lies half in the floor
            if (!RD::AimAt(at) || !E::ReadMainPlayerCameraLocation(RD::LocalPlayer(), cam)) return false;
            void* struck = nullptr;
            if (running) {
                const float len = RD::Dist(cam, at), reach = 200.f / (len > 1.f ? len : 1.f);
                ue_wrap::trace::Hit hit;
                if (ue_wrap::trace::LineHitStatDyn(RD::Hands().holdingActor, cam,
                                                   {cam.X + (at.X - cam.X) * reach, cam.Y + (at.Y - cam.Y) * reach,
                                                    cam.Z + (at.Z - cam.Z) * reach}, &hit) && hit.blocked)
                    struck = hit.actor;
            } else {
                ue_wrap::hit_result::Hit hit;
                if (ue_wrap::hit_result::ReadField(RD::LocalPlayer(), L"hitResult", &hit) && hit.blocking) struck = hit.actor;
            }
            const std::wstring cls = RD::ClassOf(struck);
            met = struck ? std::string(cls.begin(), cls.end()) : "nothing";
            return struck == wall;
        }))
        return Bad("the look never struck the wall at " + RD::Vec(at) + ", it met " + met);
    RD::Settle(3);
    bool ran = false;
    TU::OnGT([&] {
        ran = (!running || Running(true)) && Fire(true) && Fire(false);
        if (running) Running(false);
    });
    return ran ? Ok() : Bad("the press did not run");
}

// The hammer's swing at a standing piece, once the last swing or equip is over.
std::string Swing(uint32_t eid) {
    float reload = -1.f, arm = 0.f;
    if (!TU::Poll("the hand ready to swing", RD::kStepS, [&] { return ReadFloat(RD::LocalPlayer(), L"reload", reload) && reload <= 0.f; }))
        return Bad(TU::Text("the hand never came ready to swing, reload %.2f", reload));
    TU::OnGT([&] { ReadFloat(RD::LocalPlayer(), L"armLength", arm); });
    const std::string said = PressAt(eid, false);
    return said + TU::Text(" arm %.0f cm", arm);
}

// The held tool's use, at the floor ahead: its left button by the fire key, its right by the tool's own body.
// What the game's own click reads before it reaches the tool: the thing looked at, and the player's two busy states.
std::string ClickState() {
    void* const player = RD::LocalPlayer();
    ue_wrap::hit_result::Hit hit;
    if (!player || !ue_wrap::hit_result::ReadField(player, L"hitResult", &hit)) return "the look did not read";
    int32_t off = -1;
    uint8_t mask = 0;
    const bool animation = R::FindBoolProperty(R::ClassOf(player), L"animation", off, mask) && off >= 0 &&
                           (static_cast<const uint8_t*>(player)[off] & mask);
    const std::wstring struck = hit.actor ? RD::ClassOf(hit.actor) : L"nothing";
    return TU::Text("struck %ls blocking %d loose %d animation %d screen %d", struck.c_str(), hit.blocking ? 1 : 0,
                    hit.actor && E::IsActorRootSimulatingPhysics(hit.actor) ? 1 : 0, animation ? 1 : 0,
                    Component(player, L"activeInterface") ? 1 : 0);
}

// The look on the floor ahead. A loose thing lying near can take it instead, for the look wavers, and no tool works on one:
// then another spot.
constexpr float kBareUU = 20.f;
std::string AimAtBareFloor() {
    std::string aimed;
    for (const char* const spot : {"floor 100", "floor 75", "floor 60"}) {
        aimed = Aim(spot);
        if (aimed.compare(0, 2, "ok") != 0) return aimed;
        bool loose = true;
        TU::OnGT([&] {
            ue_wrap::hit_result::Hit hit;
            if (!ue_wrap::hit_result::ReadField(RD::LocalPlayer(), L"hitResult", &hit) || !hit.blocking) return;
            const FVector& at = hit.location;
            void* const own[] = {RD::LocalPlayer()};
            ue_wrap::trace::Hit around;
            const bool met = ue_wrap::trace::SphereHitChannel(own[0], {at.X, at.Y, at.Z + 3.f * kBareUU},
                                                              {at.X, at.Y, at.Z + 1.05f * kBareUU}, kBareUU, 0, own, 1, &around);
            const auto moves = [](void* actor) { return actor && E::IsActorRootSimulatingPhysics(actor); };
            loose = moves(hit.actor) || (met && around.blocked && moves(around.actor));
        });
        if (!loose) return aimed;
    }
    return Bad("a loose thing lies on every spot of floor tried");
}

std::string Use(bool right) {
    const std::string aimed = AimAtBareFloor();
    if (aimed.compare(0, 2, "ok") != 0) return aimed;
    bool ran = false;
    std::string state;
    TU::OnGT([&] {
        state = ClickState();
        if (!right) {
            ran = Fire(true) && Fire(false);
            return;
        }
        void* const tool = RD::Hands().holdingActor;
        ue_wrap::ParamFrame f(tool ? R::FindDispatchFunctionCached(R::ClassOf(tool), L"playerHandUse_RMB") : nullptr);
        ran = f.valid() && f.Set<void*>(L"player", RD::LocalPlayer()) && ue_wrap::Call(tool, f);
    });
    return ran ? Ok(state) : Bad("the tool's press did not run");
}

std::string Pocketed(uint32_t eid) {
    if (!TU::Poll("the host's nail here", RD::kStepS, [&] { return RD::PropActor(eid) != nullptr; }))
        return Bad("the nail never reached this world");
    RD::Settle();
    TU::OnGT([&] { coop::dev::drive_drill_verbs::Pocket(RD::LocalPlayer(), RD::PropActor(eid)); });
    if (!TU::Poll("the nail in the pocket", RD::kStepS, [&] {
            return coop::prop_act_request::dev::PendingId() == 0 && !RD::PropActor(eid);
        }))
        return Bad("the nail was never pocketed");
    return Ok();
}

// The box in the guest's grip, taken as a player takes it, and kept there.
std::string Carry(uint32_t eid) {
    if (!TU::Poll("the host's box here", RD::kStepS, [&] { return RD::PropActor(eid) != nullptr; }))
        return Bad("the box never reached this world");
    RD::Settle();
    std::optional<coop::director::AimedGrab> grab;
    TU::OnGT([&] { grab.emplace(RD::LocalPlayer(), RD::PropActor(eid)); });
    coop::director::GrabState state = coop::director::GrabState::Working;
    TU::Poll("the guest's grab of the box", RD::kStepS, [&] {
        state = grab->Tick();
        return state != coop::director::GrabState::Working;
    });
    if (state != coop::director::GrabState::Grabbed) return Bad(std::string("the box was not taken: ") + grab->Why());
    RD::Settle(20);
    return Ok();
}

// An ask sent past the guest's own tools: `forge <verb> <nail> x y z pitch yaw roll`.
std::string Forge(std::istringstream& in) {
    int verb = 0, nail = 0;
    N::BuildPlaceAskPayload p{};
    in >> verb >> nail >> p.loc[0] >> p.loc[1] >> p.loc[2] >> p.rot[0] >> p.rot[1] >> p.rot[2];
    p.verb = static_cast<uint8_t>(verb);
    p.nail = static_cast<uint8_t>(nail);
    p.scale[0] = p.scale[1] = p.scale[2] = 1.f;
    bool sent = false;
    TU::OnGT([&] {
        sent = harness::session_runtime::Session().SendReliableToSlot(0, N::ReliableKind::BuildPlaceAsk, &p, sizeof(p));
    });
    return sent ? Ok() : Bad("the ask was not sent");
}

// A push of the box as the guest's own body or shot gives it, then at once a `forge` for a nail in it.
std::string PushNail(std::istringstream& in) {
    uint32_t eid = 0;
    in >> eid;
    if (!TU::Poll("the host's box here", RD::kStepS, [&] { return RD::PropActor(eid) != nullptr; }))
        return Bad("the box never reached this world");
    RD::Settle();
    bool mine = false;
    TU::OnGT([&] {
        coop::prop_syncer::Claim(RD::PropActor(eid), N::PropSyncReason::BodyPush);
        mine = coop::prop_syncer::AuthorsActorHere(RD::PropActor(eid));
    });
    return mine ? Forge(in) : Bad("the push took no claim");
}

}  // namespace

bool Pieces(std::vector<void*>& out) {
    out.clear();
    return coop::building_enrol::WalkLivePieces(&Collect, &out);
}

bool CustomContentOn() {
    namespace GR = ue_wrap::game_rules;
    void* const save = ue_wrap::economy::SaveSlotPtr();
    return save && GR::WriteSavedRule(save, "customContent", "1") == GR::WriteResult::Written &&
           GR::ApplySavedToProcess(ue_wrap::world_singleton::GameInstance(), save) >= 0 &&
           ue_wrap::votv_lib::CustomContent(RD::LocalPlayer(), false);
}

int LooseNails() {
    const std::vector<void*> all = OI::InstancesWhere(&NailItem);
    int n = 0;
    for (void* o : all)
        if (o && R::IsLive(o) && o != RD::Hands().holdingActor && RD::EidOf(o) != 0) ++n;
    return n;
}

bool ReadFloat(void* obj, const wchar_t* name, float& out) {
    const int32_t off = obj && R::IsLive(obj) ? R::FindPropertyOffset(R::ClassOf(obj), name) : -1;
    if (off < 0) return false;
    std::memcpy(&out, static_cast<const uint8_t*>(obj) + off, sizeof(out));
    return true;
}

std::string GuestRun(int n, const std::string& command) {
    std::istringstream in(command);
    std::string word, cls;
    uint32_t eid = 0;
    in >> word;
    if (word == "tool") return in >> cls, Tool(cls);
    if (word == "wall") return Wall();
    if (word == "custom") {
        bool on = false;
        TU::OnGT([&] { on = CustomContentOn(); });
        return on ? Ok() : Bad("the guest's Custom Content rule could not be set on");
    }
    if (word == "dismantle") return in >> eid, PressAt(eid, true);
    if (word == "fix") return in >> eid, PressAt(eid, false);
    if (word == "use") return Use(false);
    if (word == "useright") return Use(true);
    if (word == "swing") return in >> eid, Swing(eid);
    if (word == "pocket") return in >> eid, Pocketed(eid);
    if (word == "carry") return in >> eid, Carry(eid);
    if (word == "forge") return Forge(in);
    if (word == "pushnail") return PushNail(in);
    if (word == "tally") {
        std::vector<void*> pieces;
        bool walked = false;
        int loose = 0;
        uint32_t asked = 0;
        TU::OnGT([&] {
            walked = Pieces(pieces);
            loose = LooseNails();
            asked = coop::build_place::dev::Read().asked;
        });
        return walked ? Ok(TU::Text("%zu %d %u", pieces.size(), loose, asked)) : Bad("the guest's pieces could not be walked");
    }
    if (word == "stands") {   // the host's piece is here, of its class and at its place
        FVector want{}, at{};
        in >> eid >> cls >> want.X >> want.Y >> want.Z;
        if (!TU::Poll("the host's piece here", RD::kStepS, [&] { return RD::PieceActor(eid) != nullptr; }))
            return RD::Bad("the host's piece never reached the guest");
        RD::Settle();
        bool read = false;
        std::wstring mine;
        TU::OnGT([&] {
            mine = RD::ClassOf(RD::PieceActor(eid));
            read = E::TryGetActorLocation(RD::PieceActor(eid), at);
        });
        if (!read || RD::Dist(at, want) > 2.f || !coop::building_state::SameClassName(mine, std::wstring(cls.begin(), cls.end()).c_str()))
            return RD::Fail("the guest's copy is a " + std::string(mine.begin(), mine.end()) + " at " + RD::Vec(at));
        return Ok();
    }
    if (word == "health") {
        float want = 0.f, now = -1.f;
        in >> eid >> want;
        if (!TU::Poll("the wall's health here", RD::kStepS, [&] {
                return ReadFloat(RD::PieceActor(eid), L"health", now) && now > want - 0.5f && now < want + 0.5f;
            }))
            return RD::Bad(TU::Text("the guest's copy has health %.1f, not %.1f", now, want));
        return Ok();
    }
    if (word == "units") {   // the concrete in the held wallfixer, once the host's answer to its stroke is in
        int32_t want = 0, now = -1;
        in >> want;
        if (!TU::Poll("the host's answer", RD::kStepS, [] { return coop::prop_act_request::dev::PendingId() == 0; }))
            return RD::Bad("the guest's stroke was never answered");
        TU::OnGT([&] {
            void* const tool = RD::Hands().holdingActor;
            const int32_t off = tool ? R::FindPropertyOffset(R::ClassOf(tool), L"concrete") : -1;
            if (off >= 0) std::memcpy(&now, static_cast<const uint8_t*>(tool) + off, sizeof(now));
        });
        if (now < 0) return Bad("the guest's wallfixer did not read");
        return now == want ? Ok() : RD::Fail(TU::Text("the guest's wallfixer holds %d units after a refused stroke, not %d", now, want));
    }
    if (word == "nails" || word == "nailback") {   // the hand nails in the pocket; `nailback <had>`: one more than it had
        int had = 0, now = -1;
        in >> had;
        TU::OnGT([&] {
            ue_wrap::inventory::LivePersonalStore store;
            if (!ue_wrap::inventory::ReadLivePersonalStore(store)) return;
            now = 0;
            for (const auto& record : store.records) now += record.className == L"prop_nail_C" ? 1 : 0;
        });
        if (now < 0) return Bad("the guest's pocket did not read");
        if (word == "nails") return Ok(std::to_string(now));
        return now == had + 1 ? Ok() : RD::Fail(TU::Text("the guest has %d nails in its pocket, %d before the refused one", now, had));
    }
    if (word == "own") {   // whether the guest's copy changed by its own body, with no ask of it open: gone, or mended
        std::string what;
        float hurt = 0.f, now = -1.f;
        in >> what >> eid >> hurt;
        bool own = false;
        TU::OnGT([&] {
            if (coop::prop_act_request::dev::PendingId() != 0) return;
            void* const piece = RD::PieceActor(eid);
            own = what == "gone" ? !piece : ReadFloat(piece, L"health", now) && now > hurt + 1.f;
        });
        return Ok(own ? "1" : "0");
    }
    return RD::GuestRun(n, command);
}

}  // namespace coop::dev::build_place_drill::detail
