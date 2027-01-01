// coop/dev/roll_drill_legs_more.cpp -- the roll drill's take-ups of a rug and a poster, the prop properties tool's lay, the
// guest leaving with a lay held, and its rejoin; see coop/dev/roll_drill.h. The drill's thread.

#include "roll_drill_detail.h"

#include "building_state_drill_detail.h"  // LayOwn

#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "harness/session_runtime.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <algorithm>
#include <sstream>
#include <tuple>

namespace coop::dev::roll_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace PL = coop::players;
namespace BD = coop::dev::building_state_drill::detail;
using ue_wrap::FVector;

constexpr float kTakenRollCm = 40.f;  // the taken-up roll lies this near its rug's place

// A rug to take up: the hand leg's, or one the host lays now.
bool RugToTake(Laid& rug) {
    if (H().plain.eid) {
        rug = H().plain;
        return true;
    }
    Staged roll;
    if (!SpawnHostRoll(true, false, 0.f, 100.f, roll)) return false;
    ue_wrap::CachedObjRef made;
    std::string why;
    TU::OnGT([&] { made.Set(BD::rug::LayOwn(roll.actor.Get(), false, why)); });
    if (!TU::Poll("the host's own rug with its element id", kStepS, [&] {
            rug.eid = EidOf(made.Get());
            if (rug.eid) rug.facts = FactsOf(made.Get());
            rug.actor = made;
            return rug.eid != 0;
        })) {
        TU::Invalid("the host's own lay of a rug to take up did not work: %hs", why.c_str());
        return false;
    }
    return Cmd("pwait " + std::to_string(rug.eid));
}

void Forget(uint32_t eid) {
    auto& laid = H().laid;
    laid.erase(std::remove_if(laid.begin(), laid.end(), [&](const Laid& p) { return p.eid == eid; }), laid.end());
}

// Taken up, the piece is gone from both worlds and one roll of its kind has come for it, and no second one.
bool OneForOne(uint32_t eid, const World& before, bool rug) {
    if (!Cmd("pgone " + std::to_string(eid))) return false;
    Settle();
    World now;
    if (!Look(now)) return false;
    const int piece = rug ? 0 : 1, roll = piece + 2;
    for (const auto& [who, was, is] : {std::tuple{"host", &before.host, &now.host}, std::tuple{"guest", &before.guest, &now.guest}})
        if (CountIn(*is, piece) != CountIn(*was, piece) - 1 || CountIn(*is, roll) != CountIn(*was, roll) + 1) {
            TU::Fail("the %hs holds '%hs' (rugs, posters, rug rolls, poster rolls) from '%hs'", who, is->c_str(), was->c_str());
            return false;
        }
    return true;
}

}  // namespace

// The guest's take-up call on a piece, and the host's word.
bool GuestTakes(uint32_t eid) {
    const coop::roll_act::dev::Counts base = Snapshot();
    std::string reply;
    if (!Cmd("act piece " + std::to_string(eid) + " 7", reply)) return false;
    uint32_t asks = 0;
    std::istringstream in(reply);
    if (!(in >> asks) || !asks) {
        TU::Fail("the guest's take-up sent no ask");
        return false;
    }
    Decision d;
    if (!Decided(base, d)) return false;
    if (!d.took) {
        TU::Fail("the host refused the take-up, reason %d", d.reason);
        return false;
    }
    bool lives = false;
    TU::OnGT([&] { lives = PieceActor(eid) != nullptr; });
    if (lives) {
        TU::Fail("the host still has the taken piece");
        return false;
    }
    return true;
}

bool LegTakeRug(std::string& facts) {
    Laid rug;
    Pose place;
    std::wstring file;
    if (!RugToTake(rug) || !ReadFacts(rug.facts, place, file)) return false;
    World world;
    std::vector<void*> before;
    bool walked = false;
    TU::OnGT([&] { walked = Rolls(true, before); });
    if (!Look(world)) return false;
    if (!walked) {
        TU::Invalid("the host's rolls could not be walked");
        return false;
    }
    if (!GuestTakes(rug.eid)) return false;
    void* roll = nullptr;
    uint32_t eid = 0;
    FVector at{};
    if (!TU::Poll("the taken-up roll with its element id", kStepS, [&] {
            std::vector<void*> now;
            if (!Rolls(true, now)) return false;
            for (void* a : now)
                if (std::find(before.begin(), before.end(), a) == before.end()) roll = a;
            eid = EidOf(roll);
            return eid != 0 && E::TryGetActorLocation(roll, at);
        })) {
        TU::Invalid("no roll with an element id came of the take-up");
        return false;
    }
    std::string reply;
    FVector guest{};
    if (!Cmd("prop " + std::to_string(eid), reply) || !OneForOne(rug.eid, world, true)) return false;
    std::istringstream in(reply);
    in >> guest.X >> guest.Y >> guest.Z;
    if (Dist(at, place.at) > kTakenRollCm || Dist(guest, place.at) > kTakenRollCm) {
        TU::Fail("the roll lies %.0f uu from the rug's place on the host, %.0f on the guest", Dist(at, place.at),
                 Dist(guest, place.at));
        return false;
    }
    Forget(rug.eid);
    // The roll leaves the floor to the legs after it.
    TU::OnGT([&] { E::DestroyActor(PropActor(eid)); });
    facts = TU::Text("the rug is gone on both, one roll %.0f uu from its place", Dist(at, place.at));
    return true;
}

bool LegTakePoster(std::string& facts) {
    ue_wrap::CachedObjRef poster;
    uint32_t eid = 0;
    TU::OnGT([&] {
        const float yaw = H().yaw + 20.f;
        poster.Set(SpawnPosterAt(Ahead(H().feet, yaw, 110.f), yaw + 90.f));
    });
    if (!TU::Poll("the host's plain poster with its element id", kStepS, [&] {
            eid = EidOf(poster.Get());
            return eid != 0;
        })) {
        TU::Invalid("the host could not put up a plain poster");
        return false;
    }
    std::string last;
    World world;
    if (!Cmd("pwait " + std::to_string(eid)) || !Cmd("item crowbar prop_crowbar_C") || !Look(world) || !Cmd("lastgive", last) ||
        !GuestTakes(eid) || !Cmd("give " + last) || !OneForOne(eid, world, false))
        return false;
    bool read = false, grips = false;
    TU::OnGT([&] {
        auto* const rp = PL::Registry::Get().Puppet(1);
        E::MainPlayerGrabState state{};
        read = rp && rp->valid() && E::ReadMainPlayerGrabState(rp->GetActor(), state);
        grips = read && state.grabbingActor != nullptr;
    });
    if (!read) {
        TU::Invalid("the host's puppet of the guest could not be read");
        return false;
    }
    if (grips) {
        TU::Fail("the host's puppet of the guest still grips something");
        return false;
    }
    if (!Cmd("ungrip") || !Cmd("empty")) return false;
    Forget(eid);
    facts = "the poster is gone on both, the guest grips the roll with its crowbar in hand, the puppet grips nothing";
    return true;
}

bool LegTool(std::string& facts) {
    if (!Cmd("item toolgun prop_toolgun_C")) return false;
    if (!TU::Poll("the guest's toolgun on the host", kStepS, [] { return coop::hand_item::HeldClassIs(1, L"prop_toolgun_C"); })) {
        TU::Invalid("the host never saw the toolgun in the guest's hand");
        return false;
    }
    Staged roll;
    float guestYaw = 0.f;
    if (!SpawnHostRoll(true, false, 0.f, 100.f, roll)) return false;
    const std::string eid = std::to_string(roll.eid);
    if (!Cmd("see " + eid) || !HostLooksAway(roll.actor, guestYaw)) return false;
    std::string counts, reply;
    std::vector<void*> before;
    if (!Cmd("counts", counts) || !PieceList(true, before)) return false;
    const coop::roll_act::dev::Counts base = Snapshot();
    H().birth.Reset();
    if (!Cmd("toolpress " + eid, reply)) return false;
    const float yaw = std::strtof(reply.c_str(), nullptr);
    Decision d;
    Laid piece;
    if (!Decided(base, d)) return false;
    if (!d.laid) {
        TU::Fail("the host did not lay the roll set active: %hs", d.why.c_str());
        return false;
    }
    if (!NewPiece(true, before, piece)) return false;
    Pose laid;
    std::wstring file;
    bool lives = false;
    TU::OnGT([&] { lives = roll.actor.Get() != nullptr; });
    if (lives || !ReadFacts(piece.facts, laid, file) || YawDiff(laid.rot.Yaw, yaw) > 3.f) {
        TU::Fail("the tool's lay: roll still there %d, yaw %.1f against the guest's %.1f", lives ? 1 : 0, laid.rot.Yaw, yaw);
        return false;
    }
    if (!JudgeLay(piece, nullptr, roll.key, counts, false) || !Cmd("empty")) return false;
    facts = TU::Text("one rug on both, yaw %.1f against the guest's camera %.1f", laid.rot.Yaw, yaw);
    return true;
}

bool LegLeave(std::string& facts) {
    if (!Hold(true)) return false;
    Staged roll;
    PressInfo press;
    std::vector<void*> before, now;
    uint32_t eid = 0;
    if (!IntoGuestHand(true, false, roll) || !Aim("aim floor 100", nullptr) || !Press(press) || !Held(press, eid) ||
        !PieceList(true, before) || !Cmd("leave"))
        return false;
    if (!TU::Poll("the guest gone", 120, [] { return !harness::session_runtime::Session().IsSlotWorldReady(1); })) {
        TU::Invalid("the guest never left");
        return false;
    }
    Settle();
    bool loose = false;
    TU::OnGT([&] { loose = PropActor(eid) && !E::IsMainPlayerGrabbing(LocalPlayer(), PropActor(eid)); });
    if (!PieceList(true, now)) return false;
    if (!loose || now.size() != before.size()) {
        TU::Fail("after the guest left: the roll loose %d, %zu rugs from %zu", loose ? 1 : 0, now.size(), before.size());
        return false;
    }
    H().left = true;
    TU::OnGT([&] { H().leftRoll.Set(PropActor(eid)); });
    facts = "the guest left with its lay held, the roll lies loose on the host, no piece";
    return true;
}

bool LegJoin(std::string& facts) {
    if (!H().left) {
        TU::Invalid("the join leg needs the leave leg in this run");
        return false;
    }
    if (!TU::Poll("the guest joined again", 600, [] { return GuestJoined(); })) {
        TU::Invalid("the guest never joined again");
        return false;
    }
    std::string life, counts, mine;
    if (!Cmd("life", life)) return false;
    if (life != "2") {
        TU::Invalid("the join leg's guest is in its first life: VOTVCOOP_ROLL_DRILL_REJOIN is not 1");
        return false;
    }
    int painted = 0;
    if (std::none_of(H().laid.begin(), H().laid.end(), [](const Laid& p) { return p.painted; })) {
        TU::Invalid("the join leg needs a piece with the host's picture laid in this run");
        return false;
    }
    // The host made its element ids anew when its last guest left, so each is read again from the actor it kept.
    const auto idNow = [](const ue_wrap::CachedObjRef& ref) {
        uint32_t id = 0;
        TU::OnGT([&] { id = EidOf(ref.Get()); });
        return id;
    };
    for (const Laid& p : H().laid) {
        const uint32_t id = idNow(p.actor);
        if (!id) {
            TU::Fail("a piece laid before the guest left is gone from the host, or has no element id");
            return false;
        }
        if (!Cmd("same " + std::to_string(id) + " " + p.facts)) return false;
        if (!p.painted) continue;
        if (!Cmd("painted " + std::to_string(id) + (p.rug ? " 0 " : " 1 ") + Hex(H().picture))) return false;
        ++painted;
    }
    const uint32_t left = idNow(H().leftRoll);
    if (!left) {
        TU::Fail("the roll the guest left behind is gone from the host, or has no element id");
        return false;
    }
    bool walked = false;
    TU::OnGT([&] { walked = CountsText(mine); });
    if (!Cmd("prop " + std::to_string(left)) || !Cmd("counts", counts)) return false;
    if (!walked) {
        TU::Invalid("the host's world could not be walked");
        return false;
    }
    if (counts != mine) {
        TU::Fail("the rejoined guest holds '%hs' (rugs, posters, rug rolls, poster rolls), the host '%hs'", counts.c_str(), mine.c_str());
        return false;
    }
    facts = TU::Text("%zu laid pieces stand once as the host's, %d painted, the left roll is a prop", H().laid.size(), painted);
    return true;
}

}  // namespace coop::dev::roll_drill::detail
