// coop/dev/roll_drill_guest.cpp -- the roll drill on the guest: each command the host sends, waited for on the drill's
// thread and read on the game thread; see coop/dev/roll_drill.h. An answer begins with ok, FAIL or INVALID.

#include "roll_drill_detail.h"

#include "building_state_drill_detail.h"  // CallAction
#include "drive_drill_verbs.h"            // Hold
#include "picture_drill_detail.h"         // CallPick

#include "coop/building/roll_ask.h"
#include "coop/config/config.h"
#include "coop/content_policy/policy.h"
#include "coop/custom_picture/custom_picture_dev.h"
#include "coop/dev/director/director.h"    // StartBackgroundWalk
#include "coop/dev/drill_hand.h"
#include "coop/net/session.h"
#include "coop/player/hand_item.h"
#include "coop/props/hand_give.h"
#include "coop/props/prop_act_request.h"
#include "harness/session_runtime.h"
#include "ue_wrap/actors/main_gamemode_pictures.h"
#include "ue_wrap/actors/picture_pieces.h"
#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/desk/dish_writers.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/engine/engine_player_verbs.h"
#include "ue_wrap/engine/hit_result.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <sstream>

namespace coop::dev::roll_drill::detail {
namespace {

namespace R   = ue_wrap::reflection;
namespace E   = ue_wrap::engine;
namespace RA  = coop::roll_act;
namespace CPD = coop::custom_picture::dev;
namespace PIC = coop::dev::picture_drill::detail;
namespace MGP = ue_wrap::main_gamemode_pictures;
namespace N   = coop::net;
using ue_wrap::FVector;

constexpr const wchar_t* kCrowbarCls = L"prop_crowbar_C";
constexpr const wchar_t* kToolCls    = L"tool_propProps_C";
constexpr const wchar_t* kToolPath   = L"/Game/objects/tool_propProps.tool_propProps_C";

struct Guest {
    FVector               feet{};
    float                 yaw = 0.f;
    std::wstring          row, cls, key;  // the roll the host offered, as this world holds it
};
Guest g;

void EmptyHands() {
    const E::MainPlayerGrabState state = Hands();
    if (state.grabbingActor) E::ReleaseMainPlayerGrabIfHolding(LocalPlayer(), state.grabbingActor);
    if (state.holdingActor) coop::dev::drill_hand::TakeIntoHandNow(L"None", nullptr);
}

std::string Press() {
    Pose preview;
    std::string why;
    RA::dev::Counts counts;
    TU::OnGT([&] {
        void* const roll = HeldRoll();
        if (!roll || !PreviewOf(roll, IsPosterRoll(ClassOf(roll)), preview)) {
            why = "no roll in the hand, or its preview did not read";
            return;
        }
        counts = RA::dev::Read();
        if (!PressFire()) why = "the fire key's handlers did not run";
    });
    if (!why.empty()) return Bad(why);
    return Ok(PoseText(preview) + TU::Text(" %u %u %u", counts.drops, counts.asks, counts.swallowed));
}

// The pressed roll is dropped and bound, and its ask stays unsent.
std::string Held(uint32_t drops0, uint32_t asks0) {
    uint32_t eid = 0;
    if (!TU::Poll("the pressed roll dropped and bound", kStepS, [&] {
            eid = EidOf(E::ReadMainPlayerDroppedItem(LocalPlayer()));
            return RA::dev::Read().drops == drops0 + 1 && eid != 0;
        }))
        return Bad("the guest's pressed roll was never dropped and bound");
    Settle(kSettlePolls * 2);
    uint32_t asks = 0;
    TU::OnGT([&] { asks = RA::dev::Read().asks; });
    if (asks != asks0) return Bad("the ask was not held: roll_act_hold is not ask on the guest");
    return Ok(std::to_string(eid));
}

// A second press while a lay is under way: swallowed, the roll in the hand kept.
std::string SecondPress() {
    RA::dev::Counts before;
    void* held = nullptr;
    bool ran = false;
    TU::OnGT([&] {
        held = HeldRoll();
        before = RA::dev::Read();
        ran = held && PressFire();
    });
    if (!ran) return Bad("no second roll in the hand, or the press did not run");
    if (!TU::Poll("the second press swallowed, or its roll dropped", kStepS, [&] {
            const RA::dev::Counts now = RA::dev::Read();
            return now.drops > before.drops || now.swallowed > before.swallowed;
        }))
        return Bad("the second press was neither swallowed nor dropped");
    Settle();
    bool dropped = false, kept = false;
    uint32_t swallowed = 0;
    TU::OnGT([&] {
        const RA::dev::Counts now = RA::dev::Read();
        dropped = now.drops > before.drops;
        swallowed = now.swallowed - before.swallowed;
        kept = Hands().holdingActor == held;
    });
    if (dropped) return Fail("the second roll was dropped");
    if (!kept) return Fail("the second roll left the hand");
    if (swallowed != 1) return Fail(TU::Text("the second press was swallowed %u times", swallowed));
    return Ok();
}

// The roll in the hand dropped by the game's own drop, no lay under way.
std::string Drop() {
    std::string why;
    TU::OnGT([&] {
        void* const player = LocalPlayer();
        if (!HeldRoll()) {
            why = "no roll in the hand to drop";
            return;
        }
        void* const before = E::ReadMainPlayerDroppedItem(player);
        E::InvokeMainPlayerSimulateDrop(player, true, true, true);
        void* const after = E::ReadMainPlayerDroppedItem(player);
        if (!after || after == before) why = "the game dropped nothing";
    });
    return why.empty() ? Ok() : Bad(why);
}

// A request sent past the guest's own checks, as `send <family> <eid> <op> <junk> <n> f...`.
std::string Send(std::istringstream& in) {
    int family = 0, op = 0, junk = 0, floats = 0;
    uint32_t eid = 0;
    static uint16_t sId = 0x7D00;
    in >> family >> eid >> op >> junk >> floats;
    N::PropActRequestPayload p{};
    p.id = ++sId;
    p.family = static_cast<uint8_t>(family);
    p.eid = eid;
    p.verb[0] = static_cast<char>(op);
    for (int i = 0; i < floats && i < 6; ++i) {
        std::string word;
        in >> word;
        const float f = std::strtof(word.c_str(), nullptr);  // reads nan too
        std::memcpy(p.verb + 1 + i * sizeof(float), &f, sizeof(f));
    }
    if (junk) p.verb[RA::kLayAtBytes] = 1;
    bool sent = false;
    TU::OnGT([&] { sent = harness::session_runtime::Session().SendReliableToSlot(0, N::ReliableKind::PropActRequest, &p, sizeof(p)); });
    return sent ? Ok() : Bad("the request was not sent");
}

// The piece's or roll's own action, as the player's E menu calls it.
std::string Act(std::istringstream& in) {
    std::string kind;
    uint32_t eid = 0;
    int action = 0;
    in >> kind >> eid >> action;
    auto find = [&] { return kind == "piece" ? PieceActor(eid) : PropActor(eid); };
    if (!TU::Poll("the host's thing here", kStepS, [&] { return find() != nullptr; })) return Bad("the thing never reached this world");
    RA::dev::Counts before, after;
    bool ran = false;
    float yaw = 0.f;
    TU::OnGT([&] {
        void* const thing = find();
        before = RA::dev::Read();
        yaw = E::GetCameraRotation().Yaw;
        ran = thing && coop::dev::building_state_drill::detail::rug::CallAction(thing, static_cast<uint8_t>(action));
        after = RA::dev::Read();
    });
    if (!ran) return Bad("the action did not run");
    return Ok(TU::Text("%u %u %.2f", after.asks - before.asks, after.cancels - before.cancels, yaw));
}

std::string Same(std::istringstream& in) {
    uint32_t eid = 0;
    std::string facts;
    in >> eid;
    std::getline(in >> std::ws, facts);
    if (!TU::Poll("the host's piece here", kStepS, [&] { return PieceActor(eid) != nullptr; }))
        return Bad("the piece of eid " + std::to_string(eid) + " never reached this world");
    Settle();
    bool same = false;
    std::string why;
    TU::OnGT([&] { same = FactsMatch(PieceActor(eid), facts, why); });
    return same ? Ok() : Fail("the guest's copy is " + why);
}

std::string Pick(std::istringstream& in) {
    int list = 0;
    std::string hex;
    in >> list >> hex;
    const std::wstring name = Unhex(hex);
    bool all = false;
    TU::OnGT([&] { all = coop::content_policy::CurrentMode() == coop::content_policy::Mode::All; });
    if (!all) return Bad("the guest's content.custom is not all");
    const uint8_t want = static_cast<uint8_t>(list == 0 ? MGP::List::Rugs : MGP::List::Posters);
    std::wstring mv;
    if (!TU::Poll("the host's picture held and listed here", 120, [&] {
            CPD::Row row;
            return CPD::RowOf(want, name, row) && CPD::Held(row.id) && CPD::MvName(row.id, mv);
        }))
        return Bad("the host's picture was never held here");
    std::wstring now;
    TU::OnGT([&] {
        void* const roll = HeldRoll();
        void* texture = nullptr;
        if (roll && ue_wrap::picture_pieces::ReadTexture(roll, texture))
            UE_LOGI("roll-act: before its pick the held roll shows the texture %ls", texture ? R::ToString(R::NameOf(texture)).c_str() : L"none");
        if (roll && PIC::CallPick(roll, mv)) now = FileOf(roll);
    });
    return now == mv ? Ok() : Bad("the guest's pick did not set the held roll's name");
}

std::string Painted(std::istringstream& in) {
    uint32_t eid = 0;
    int list = 0;
    std::string hex;
    in >> eid >> list >> hex;
    const std::wstring name = Unhex(hex);
    const uint8_t want = static_cast<uint8_t>(list == 0 ? MGP::List::Rugs : MGP::List::Posters);
    std::wstring named = L"?";
    if (!TU::Poll("the guest's copy painted with the host's picture", 60, [&] {
            void* const copy = PieceActor(eid);
            CPD::Row row;
            void* shown = nullptr;
            if (!copy) return false;
            named = FileOf(copy);
            return named == name && CPD::RowOf(want, name, row) && CPD::HeldTexture(row.id) &&
                   ue_wrap::picture_pieces::ReadTexture(copy, shown) && shown == CPD::HeldTexture(row.id);
        }))
        return Bad("the guest's copy was never painted with the picture; it names " +
                   std::string(named.begin(), named.end()));
    return Ok();
}

std::string Item(std::istringstream& in) {
    std::string row, cls;
    in >> row >> cls;
    const std::wstring wrow(row.begin(), row.end()), wcls(cls.begin(), cls.end());
    TU::OnGT([&] {
        EmptyHands();
        coop::dev::drill_hand::TakeIntoHandNow(wrow.c_str(), wcls.c_str());
    });
    if (!TU::Poll("the item in the hand", kStepS, [&] { return ClassOf(Hands().holdingActor) == wcls; }))
        return Bad("the hand never held " + cls);
    return Ok();
}

// The host's give arrives: the roll is in the guest's grip and the crowbar still in its hand.
std::string Give(uint32_t before) {
    uint32_t eid = 0;
    if (!TU::Poll("the host's give", kStepS, [&] {
            eid = coop::hand_give::dev::LastGiveEid();
            return eid != before;
        }))
        return Bad("no give arrived");
    if (!TU::Poll("the given roll in the grip", kStepS, [&] { return PropActor(eid) && Hands().grabbingActor == PropActor(eid); }))
        return Bad("the give arrived and the grip never took the roll");
    Settle();
    bool gripped = false, bar = false;
    TU::OnGT([&] {
        gripped = Hands().grabbingActor == PropActor(eid);
        bar = ClassOf(Hands().holdingActor) == kCrowbarCls;
    });
    if (!gripped) return Fail("the guest's grip does not hold the roll");
    if (!bar) return Fail("the crowbar left the guest's hand");
    return Ok(std::to_string(eid));
}

// The prop properties tool's press on the guest's copy, set active, as its own drill makes it.
std::string ToolPress(uint32_t eid) {
    std::string why;
    float yaw = 0.f;
    TU::OnGT([&] {
        ue_wrap::asset_load::LoadObjectByPath(kToolPath);
        void* const toolCls = ue_wrap::object_index::ClassByName(kToolCls);
        void* const target = PropActor(eid);
        void* const gun = coop::hand_item::LocalHandActor();
        FVector at{}, tgt{};
        if (!toolCls || !target || !gun || ClassOf(gun) != L"prop_toolgun_C" || !E::TryGetActorLocation(LocalPlayer(), at) ||
            !E::TryGetActorLocation(target, tgt)) {
            why = "the tool's class, the toolgun in the hand or the roll is missing";
            return;
        }
        void* const tool = ue_wrap::dish_writers::SpawnTool(toolCls, {at.X, at.Y, at.Z + 60.f});
        if (!tool) {
            why = "the tool did not spawn";
            return;
        }
        bool wrote = true;
        const wchar_t* const kFlags[] = {L"isStatic", L"isFrozen", L"isActive", L"isSleeping"};
        for (const wchar_t* flag : kFlags) {
            int32_t off = -1;
            uint8_t mask = 0;
            if (!R::FindBoolProperty(toolCls, flag, off, mask) || off < 0) {
                wrote = false;
                continue;
            }
            uint8_t& byte = static_cast<uint8_t*>(tool)[off];
            byte = std::wcscmp(flag, L"isActive") == 0 ? static_cast<uint8_t>(byte | mask) : static_cast<uint8_t>(byte & ~mask);
        }
        yaw = E::GetCameraRotation().Yaw;
        if (!wrote || !ue_wrap::hit_result::WriteField(gun, L"outHit", target, ue_wrap::prop::GetStaticMesh(target), tgt) ||
            !ue_wrap::dish_writers::CallToolInit(tool, gun))
            why = "the tool's fields, outHit or init did not take";
        if (R::IsLive(tool)) E::DestroyActor(tool);
    });
    return why.empty() ? Ok(TU::Text("%.2f", yaw)) : Bad(why);
}

std::string See(uint32_t eid) {
    if (!TU::Poll("the host's roll here", kStepS, [&] {
            void* const roll = PropActor(eid);
            if (!roll) return false;
            g.row = ue_wrap::prop::GetPropNameString(roll);
            g.cls = ClassOf(roll);
            g.key = KeyOf(roll);
            return !g.key.empty() && g.key != L"None";
        }))
        return Bad("the host's roll never reached this world");
    return Ok();
}

// The offered roll goes into the hand with the same row, class and key, the host's copy gone first: the game's own
// updateHold builds the hand item.
std::string TakeHand(uint32_t eid) {
    if (!TU::Poll("the host's roll gone", kStepS, [&] { return PropActor(eid) == nullptr; }))
        return Bad("the host's roll never left this world");
    TU::OnGT([&] {
        EmptyHands();
        coop::dev::drill_hand::TakeIntoHandNow(g.row.c_str(), g.cls.c_str(), nullptr, g.key.c_str());
    });
    bool held = false;
    TU::Poll("the roll in the hand", kStepS, [&] {
        held = ClassOf(Hands().holdingActor) == g.cls;
        return held;
    });
    return held ? Ok() : Bad("the hand never held the roll");
}

// A walk to a piece the host named, ending within arm's reach of it.
// Where a player stands to reach `piece`: the floor in front of one that hangs on a wall, the piece itself when it lies. A
// hung piece faces along its own X, and its place, inside the wall, is on no walkable ground.
constexpr float kBeforeCm = 100.f;

FVector StandFor(void* piece, const FVector& at) {
    const FVector f = E::GetActorForwardVector(piece);
    if (std::fabs(f.Z) > 0.5f) return at;
    for (const float side : {1.f, -1.f}) {
        const FVector by{at.X + f.X * side * kBeforeCm, at.Y + f.Y * side * kBeforeCm, at.Z};
        const FVector off{at.X + f.X * side * 5.f, at.Y + f.Y * side * 5.f, at.Z};
        ue_wrap::trace::Hit hit;
        if (ue_wrap::trace::LineHitStatDyn(LocalPlayer(), off, by, &hit) && hit.blocked) continue;
        if (!ue_wrap::trace::LineHitStatDyn(LocalPlayer(), by, {by.X, by.Y, by.Z - 400.f}, &hit) || !hit.blocked) continue;
        UE_LOGI("roll-act: the piece hangs at (%.0f,%.0f,%.0f), the floor before it is at (%.0f,%.0f,%.0f)", at.X, at.Y, at.Z,
                hit.point.X, hit.point.Y, hit.point.Z);
        return hit.point;
    }
    return at;
}

std::string Near(uint32_t eid) {
    if (!TU::Poll("the host's piece here", kStepS, [&] { return PieceActor(eid) != nullptr; }))
        return Bad("the piece never reached this world");
    std::shared_ptr<coop::director::BackgroundWalk> walk;
    TU::OnGT([&] {
        void* const piece = PieceActor(eid);
        FVector at{};
        if (!piece || !E::TryGetActorLocation(piece, at)) return;
        const FVector to = StandFor(piece, at);
        walk = coop::director::StartBackgroundWalk(to, to.Z == at.Z ? 150.f : 60.f, 150, false, piece);
    });
    if (!walk || !TU::Poll("the walk to the piece", 160, [&] { return walk->state.load() != 0; }) || walk->state.load() != 1)
        return Bad("the guest could not walk to the piece");
    return Ok();
}

// The `type` of a thing as this peer holds it: a laid piece, a prop, or what is in the hand.
std::string TypeAt(std::istringstream& in) {
    std::string kind;
    uint32_t eid = 0;
    in >> kind >> eid;
    const bool piece = kind == "piece";
    auto find = [&] { return piece ? PieceActor(eid) : PropActor(eid); };
    if (!TU::Poll("the host's thing here", kStepS, [&] { return find() != nullptr; }))
        return Bad("the thing never reached this world");
    int32_t type = -1;
    TU::OnGT([&] { type = TypeOf(find()); });
    return Ok(std::to_string(type));
}

// The dropped roll into the hand by the game's own pickup, asked of the host; its type as the hand holds it.
std::string PickUp(uint32_t eid) {
    if (!TU::Poll("the host's roll here", kStepS, [&] { return PropActor(eid) != nullptr; }))
        return Bad("the roll never reached this world");
    std::wstring cls;
    TU::OnGT([&] {
        cls = ClassOf(PropActor(eid));
        EmptyHands();
        coop::dev::drive_drill_verbs::Hold(LocalPlayer(), PropActor(eid));
    });
    int32_t type = -1;
    if (!TU::Poll("the roll in the hand", kStepS, [&] {
            void* const held = Hands().holdingActor;
            if (coop::prop_act_request::dev::PendingId() != 0 || ClassOf(held) != cls) return false;
            type = TypeOf(held);
            return true;
        }))
        return Bad("the hand never held the roll");
    return Ok(std::to_string(type));
}

}  // namespace

std::string GuestRun(int, const std::string& command) {
    std::istringstream in(command);
    std::string word;
    uint32_t eid = 0;
    in >> word;
    if (word == "base") {
        bool read = false, clear = false;
        TU::OnGT([&] {
            read = E::TryGetActorLocation(LocalPlayer(), g.feet);
            // The legs' ahead: the direction nearest to the look with the floor in sight as far as a leg stands a thing.
            const float look = E::GetCameraRotation().Yaw;
            for (int step = 0; read && !clear && step < kRoundSteps; ++step) {
                FVector close{}, off{};
                g.yaw = RoundFrom(look, step);
                clear = FloorAt(g.feet, g.yaw, 100.f, close) && ClearView(close) && FloorAt(g.feet, g.yaw, 150.f, off) &&
                        ClearView(off) && std::fabs(close.Z - off.Z) < 2.f;
            }
        });
        if (!clear) return Bad("no floor in sight 100 and 150 cm from the guest's stand, in any direction");
        return Ok(Vec(g.feet) + TU::Text(" %.2f", g.yaw));
    }
    if (word == "clear") {
        bool cleared = false;
        TU::OnGT([&] { cleared = LetPiecesThrough(); });
        return cleared ? Ok() : Bad("the guest's pieces could not be walked");
    }
    if (word == "see") return in >> eid, See(eid);
    if (word == "hand") return in >> eid, TakeHand(eid);
    if (word == "aim") return GuestAim(in, g.feet, g.yaw);
    if (word == "top" || word == "edge") return in >> eid, GuestAimCrate(eid, word == "edge");
    if (word == "look") {
        FVector at{};
        in >> at.X >> at.Y >> at.Z;
        float yaw = 0.f;
        TU::OnGT([&] { AimAt(at); });
        Settle();
        TU::OnGT([&] { yaw = E::GetCameraRotation().Yaw; });
        return Ok(TU::Text("%.2f", yaw));
    }
    if (word == "press") return Press();
    if (word == "held") {
        uint32_t drops = 0, asks = 0;
        in >> drops >> asks;
        return Held(drops, asks);
    }
    if (word == "second") return SecondPress();
    if (word == "again") {
        uint32_t drops = 0, swallowed = 0;
        bool dropped = false;
        in >> drops >> swallowed;
        if (!TU::Poll("the next press dropped, or swallowed", kStepS, [&] {
                dropped = RA::dev::Read().drops > drops;
                return dropped || RA::dev::Read().swallowed > swallowed;
            }))
            return Bad("the next press was neither dropped nor swallowed");
        return dropped ? Ok() : Fail("the next press was swallowed: the refused lay never ended");
    }
    if (word == "drop") return Drop();
    if (word == "send") return Send(in);
    if (word == "act") return Act(in);
    if (word == "same") return Same(in);
    if (word == "pick") return Pick(in);
    if (word == "painted") return Painted(in);
    if (word == "item") return Item(in);
    if (word == "toolpress") return in >> eid, ToolPress(eid);
    if (word == "arm" || word == "release") {
        bool armed = false;
        TU::OnGT([&] {
            if (word == "arm") RA::dev::Arm();
            else RA::dev::Release();
            armed = RA::dev::Holding(RA::dev::Hold::Ask);
        });
        if (word == "arm" && !armed) return Bad("roll_act_hold is not ask on the guest");
        return Ok();
    }
    if (word == "counts") {
        std::string counts;
        bool read = false;
        TU::OnGT([&] { read = CountsText(counts); });
        return read ? Ok(counts) : Bad("the guest's world could not be walked");
    }
    if (word == "gone") {
        std::string hex;
        int empty = 0;
        in >> hex >> empty;
        const std::wstring key = Unhex(hex);
        if (!TU::Poll("the roll gone here", kStepS,
                      [&] { return LiveRollsKeyed(key) == 0 && (!empty || !Hands().holdingActor); }))
            return Bad("the guest still has the roll, or holds something");
        return Ok();
    }
    if (word == "holds") {
        std::string hex;
        in >> hex;
        const std::wstring key = Unhex(hex);
        bool holds = false;
        TU::OnGT([&] { holds = KeyOf(Hands().holdingActor) == key; });
        return holds ? Ok() : Fail("the second roll is not in the guest's hand");
    }
    if (word == "pwait" || word == "pgone") {
        in >> eid;
        const bool want = word == "pwait";
        if (!TU::Poll("the host's piece", kStepS, [&] { return (PieceActor(eid) != nullptr) == want; }))
            return Bad(want ? "the piece never reached this world" : "the piece never left this world");
        return Ok();
    }
    if (word == "prop") {
        in >> eid;
        if (!TU::Poll("the host's prop here", kStepS, [&] { return PropActor(eid) != nullptr; }))
            return Bad("the prop never reached this world");
        Settle();
        FVector at{};
        bool read = false;
        TU::OnGT([&] { read = E::TryGetActorLocation(PropActor(eid), at); });
        return read ? Ok(Vec(at)) : Bad("the prop's place did not read");
    }
    if (word == "lines") {
        uint32_t lines = 0;
        TU::OnGT([&] { lines = RefusalLines(); });
        return Ok(std::to_string(lines));
    }
    if (word == "oneline") {
        uint32_t before = 0, now = 0;
        in >> before;
        if (!TU::Poll("a refusal line", kStepS, [&] { return RefusalLines() > before; })) return Bad("the guest got no line");
        Settle();
        TU::OnGT([&] { now = RefusalLines(); });
        return now == before + 1 ? Ok() : Fail(TU::Text("the guest got %u lines, expected one", now - before));
    }
    if (word == "ended") {
        in >> eid;
        if (!TU::Poll("the guest's ask closed", kStepS, [&] {
                return !coop::prop_act_request::NewestWanted(static_cast<uint8_t>(N::PropActFamily::Roll), eid);
            }))
            return Bad("the guest's ask was never closed");
        return Ok();
    }
    if (word == "lastgive") {
        uint32_t last = 0;
        TU::OnGT([&] { last = coop::hand_give::dev::LastGiveEid(); });
        return Ok(std::to_string(last));
    }
    if (word == "give") return in >> eid, Give(eid);
    if (word == "ungrip" || word == "empty") {
        TU::OnGT([&] { EmptyHands(); });
        return Ok();
    }
    if (word == "near") return in >> eid, Near(eid);
    if (word == "type") return TypeAt(in);
    if (word == "pickup") return in >> eid, PickUp(eid);
    if (word == "candle") return GuestCandle(in);
    if (word == "leave") return Ok();
    if (word == "life") return Ok(coop::config::ReadEnv("VOTVCOOP_ROLL_DRILL_REJOIN") == "1" ? "2" : "1");
    return Bad("an unknown command: " + command);
}

}  // namespace coop::dev::roll_drill::detail
