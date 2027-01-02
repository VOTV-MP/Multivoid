// coop/dev/roll_drill_legs.cpp -- the roll drill's lays of the green arm: by the menu's call, from the hand, the host's
// picture, a second press, a roll moved or taken while the ask is held, and on a crate, its edge and beside a wall; see
// coop/dev/roll_drill.h. The drill's thread.

#include "roll_drill_detail.h"

#include "coop/building/building_state.h"  // SameClassName
#include "coop/dev/director/aimed_grab.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/props/prop_drive_host.h"
#include "coop/props/prop_record_awaits.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_attach.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/engine/engine_pawn.h"

#include <optional>
#include <sstream>

namespace coop::dev::roll_drill::detail {
namespace {

namespace E  = ue_wrap::engine;
namespace PL = coop::players;
using ue_wrap::FVector;

constexpr float kFarCm = 1500.f;       // the moved roll, past the host's reach and its pose slack
constexpr int32_t kMapPosterType = 8;  // the map's picture in the game's list of posters

void* GuestBody() {
    auto* const rp = PL::Registry::Get().Puppet(1);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

// What a lay from the hand reads before the press and judges after it.
struct Lay {
    bool                        rug = true;
    std::string                 counts;  // the guest's
    std::vector<void*>          before;  // the host's pieces of the kind
    coop::roll_act::dev::Counts base;    // the host's decisions
    PressInfo                   press;
};

bool Pressed(Lay& lay) {
    if (!Cmd("counts", lay.counts) || !PieceList(lay.rug, lay.before)) return false;
    lay.base = Snapshot();
    return Press(lay.press);
}

// The host's decision is a lay, and its one new piece.
bool Laid_(const Lay& lay, Laid& piece) {
    Decision d;
    if (!Decided(lay.base, d)) return false;
    if (!d.laid) {
        TU::Fail("the host refused the lay, reason %d", d.reason);
        return false;
    }
    return NewPiece(lay.rug, lay.before, piece);
}

// A plain rug roll into the hand, aimed by `aim`, pressed, and laid as the preview showed it.
bool PlainLay(const std::string& aim, Laid& piece, std::string& facts) {
    Staged roll;
    Lay lay;
    if (!IntoGuestHand(true, false, roll) || !Aim(aim, nullptr) || !Pressed(lay) || !Laid_(lay, piece) ||
        !JudgeLay(piece, &lay.press.preview, roll.key, lay.counts, true))
        return false;
    facts = TU::Text("laid at %.2f %.2f %.2f as the preview showed", lay.press.preview.at.X, lay.press.preview.at.Y,
                     lay.press.preview.at.Z);
    return true;
}

// `name` as the piece or roll holds it is the host's picture file; FAIL, and said, when not.
bool NamesPicture(const std::wstring& name, const char* on) {
    if (name == H().picture) return true;
    TU::Fail("%hs names %ls, not the host's picture", on, name.c_str());
    return false;
}

bool PieceNames(const Laid& piece, const char* on) {
    Pose at;
    std::wstring file;
    if (!ReadFacts(piece.facts, at, file)) {
        TU::Invalid("the laid piece's facts did not read");
        return false;
    }
    return NamesPicture(file, on);
}

bool Painted(const Laid& piece) {
    return Cmd("painted " + std::to_string(piece.eid) + (piece.rug ? " 0 " : " 1 ") + Hex(H().picture));
}

// Both players look at the plain rug, for the picture of the two windows.
bool ShowRug() {
    Pose at;
    std::wstring file;
    if (!H().plain.eid || !ReadFacts(H().plain.facts, at, file)) return true;
    if (!Cmd("look " + Vec(at.at))) return false;
    TU::OnGT([&] { AimAt(at.at); });
    Settle(40);
    UE_LOGI("roll-act: PICTURE both look at the rug");
    Settle(30);
    return true;
}

// The crate is 49 uu high about its own middle; born lower, the floor throws it out and it may come to rest on its side.
constexpr float kCrateUpUU = 25.f;

bool CrateStands(uint32_t& eid) {
    if (!ClearStage()) return false;
    bool stands = false;
    TU::OnGT([&] {
        FVector floor{};
        if (!H().box.Get() && FloorAt(H().feet, H().yaw, 110.f, floor))
            H().box.Set(SpawnBoxAt({floor.X, floor.Y, floor.Z + kCrateUpUU}));
        stands = H().box.Get() != nullptr;
    });
    if (!stands || !TU::Poll("the crate's element id", kStepS, [&] {
            eid = EidOf(H().box.Get());
            return eid != 0;
        })) {
        TU::Invalid("the host could not stand a crate");
        return false;
    }
    return true;
}

bool CrateLeg(const char* word, std::string& facts) {
    uint32_t eid = 0;
    Laid piece;
    return CrateStands(eid) && PlainLay(std::string(word) + " " + std::to_string(eid), piece, facts);
}

}  // namespace

bool HostLooksAway(const ue_wrap::CachedObjRef& thing, float& guestYaw) {
    FVector at{};
    TU::OnGT([&] { E::TryGetActorLocation(thing.Get(), at); });
    std::string reply;
    if (!Cmd("look " + Vec(at), reply)) return false;
    const float yaw = guestYaw = std::strtof(reply.c_str(), nullptr);
    // The host looks 90 degrees off: a lay turned by the host's camera shows.
    TU::OnGT([&] { E::SetControlRotation(E::GetController(LocalPlayer()), {0.f, yaw + 90.f, 0.f}); });
    if (!TU::Poll("the guest's look on the host, and the host's own turned away", kStepS, [&] {
            auto* const rp = PL::Registry::Get().Puppet(1);
            return rp && rp->valid() && YawDiff(rp->GetSyncedAimRotation().Yaw, yaw) <= 1.f &&
                   YawDiff(E::GetCameraRotation().Yaw, yaw + 90.f) <= 1.f;
        })) {
        TU::Invalid("the host never saw the guest look at %.1f with its own camera at 90 degrees from it", yaw);
        return false;
    }
    return true;
}

bool LegStart(std::string& facts) {
    std::string reply;
    if (!Cmd("base", reply)) return false;
    std::istringstream in(reply);
    bool floor = false;
    if (in >> H().feet.X >> H().feet.Y >> H().feet.Z >> H().yaw)
        TU::OnGT([&] {
            FVector at{};
            floor = FloorAt(H().feet, H().yaw, 100.f, at);
        });
    if (!floor) {
        TU::Invalid("the guest's stand lacks floor 100 cm ahead: '%hs'", reply.c_str());
        return false;
    }
    facts = "the guest stands at " + Vec(H().feet) + TU::Text(" looking %.1f", H().yaw);
    return true;
}

bool LegHere(std::string& facts) {
    Staged roll;
    if (!SpawnHostRoll(true, false, 0.f, 100.f, roll)) return false;
    const std::string eid = std::to_string(roll.eid);
    float guestYaw = 0.f;
    if (!Cmd("see " + eid) || !HostLooksAway(roll.actor, guestYaw)) return false;
    std::string reply;
    Lay lay;
    if (!Cmd("counts", lay.counts) || !PieceList(true, lay.before)) return false;
    lay.base = Snapshot();
    H().birth.Reset();
    if (!Cmd("act prop " + eid + " 4", reply)) return false;
    std::istringstream in(reply);
    uint32_t asks = 0, cancels = 0;
    float yaw = 0.f;
    if (!(in >> asks >> cancels >> yaw)) {
        TU::Invalid("the guest's act did not read: '%hs'", reply.c_str());
        return false;
    }
    if (!asks) {
        TU::Fail("the guest's own call sent no ask");
        return false;
    }
    Laid piece;
    if (!Laid_(lay, piece)) return false;
    bool lives = false;
    TU::OnGT([&] { lives = roll.actor.Get() != nullptr; });
    if (lives) {
        TU::Fail("the host still has the roll");
        return false;
    }
    Pose laid;
    std::wstring file;
    if (!ReadFacts(piece.facts, laid, file) || YawDiff(laid.rot.Yaw, yaw) > 3.f) {
        TU::Fail("laid with yaw %.1f, the guest looked %.1f", laid.rot.Yaw, yaw);
        return false;
    }
    if (!JudgeLay(piece, nullptr, roll.key, lay.counts, true)) return false;
    facts = TU::Text("one rug on both, yaw %.1f against the guest's camera %.1f", laid.rot.Yaw, yaw);
    return true;
}

bool LegHand(std::string& facts) {
    Laid piece;
    if (!PlainLay("aim floor 100", piece, facts)) return false;
    H().plain = piece;
    return true;
}

bool LegPicRug(std::string& facts) {
    if (!ShowRug() || !EnsurePictures()) return false;
    Staged roll;
    Lay lay;
    Laid piece;
    if (!IntoGuestHand(true, true, roll) || !Cmd("pick 0 " + Hex(H().picture)) || !Aim("aim floor 100", nullptr) ||
        !Pressed(lay) || !Laid_(lay, piece) || !PieceNames(piece, "the host's rug"))
        return false;
    piece.painted = true;
    if (!Painted(piece) || !JudgeLay(piece, nullptr, roll.key, lay.counts, true)) return false;
    facts = "the host's rug names its picture, the guest's copy is painted with it";
    return true;
}

bool LegPicPoster(std::string& facts) {
    if (!EnsurePictures() || !Hold(true)) return false;
    Staged roll;
    Lay lay;
    lay.rug = false;
    uint32_t eid = 0;
    if (!IntoGuestHand(false, true, roll) || !Cmd("pick 1 " + Hex(H().picture)) ||
        !Aim("aim wall", nullptr) || !Pressed(lay) || !Held(lay.press, eid))
        return false;
    if (!TU::Poll("the dropped roll's record", kStepS, [&] { return !coop::prop_record_awaits::StillAwaited(roll.key); })) {
        TU::Invalid("the dropped roll's record never settled");
        return false;
    }
    std::wstring name;
    TU::OnGT([&] { name = FileOf(PropActor(eid)); });
    if (!NamesPicture(name, "the host's dropped roll")) return false;
    Laid piece;
    if (!Hold(false) || !Laid_(lay, piece) || !PieceNames(piece, "the host's poster")) return false;
    piece.painted = true;
    if (!Painted(piece) || !JudgeLay(piece, &lay.press.preview, roll.key, lay.counts, true)) return false;
    facts = "the dropped roll and the laid poster name the host's picture, the copy is painted, at the preview";
    return true;
}

// The level's own map poster, which is a type of its class and no class of its own, taken up by the guest and hung again: the
// type is the same on both peers while it hangs, as a roll, in the hand and hung once more.
bool LegMapPoster(std::string& facts) {
    uint32_t eid = 0;
    int32_t type = -1;
    TU::OnGT([&] {
        std::vector<void*> posters;
        if (!Pieces(false, posters)) return;
        for (void* piece : posters)
            if (coop::building_state::SameClassName(ClassOf(piece), L"poster_C") && TypeOf(piece) == kMapPosterType) {
                eid = EidOf(piece);
                type = kMapPosterType;
                return;
            }
    });
    if (!eid) {
        TU::Invalid("the level holds no map poster with an element id");
        return false;
    }
    const std::string want = std::to_string(type), id = std::to_string(eid);
    auto guestReads = [&](const std::string& command, const char* when) {
        std::string reply;
        if (!Cmd(command, reply)) return false;
        if (reply == want) return true;
        TU::Fail("%hs the guest's copy has type %hs, the host's %hs", when, reply.c_str(), want.c_str());
        return false;
    };
    if (!Cmd("pwait " + id) || !guestReads("type piece " + id, "while it hangs") || !Cmd("near " + id)) return false;
    std::vector<void*> before;
    bool walked = false;
    TU::OnGT([&] { walked = Rolls(false, before); });
    if (!walked) {
        TU::Invalid("the host's rolls could not be walked");
        return false;
    }
    if (!GuestTakes(eid)) return false;
    uint32_t rollEid = 0;
    int32_t rollType = -1;
    std::wstring key;
    if (!TU::Poll("the taken-up roll with its element id", kStepS, [&] {
            std::vector<void*> now;
            if (!Rolls(false, now)) return false;
            for (void* roll : now) {
                if (std::find(before.begin(), before.end(), roll) != before.end()) continue;
                rollEid = EidOf(roll);
                rollType = TypeOf(roll);
                key = KeyOf(roll);
            }
            return rollEid != 0;
        })) {
        TU::Invalid("no roll with an element id came of the take-up");
        return false;
    }
    if (rollType != type) {
        TU::Fail("the host's roll has type %d, its poster had %d", rollType, type);
        return false;
    }
    const std::string roll = std::to_string(rollEid);
    std::string reply;
    if (!guestReads("type prop " + roll, "as a roll") || !Cmd("base", reply) || !guestReads("pickup " + roll, "in the hand"))
        return false;
    Lay lay;
    lay.rug = false;
    Laid piece;
    H().birth.Reset();
    if (!Aim("aim wall", nullptr) || !Pressed(lay) || !Laid_(lay, piece) ||
        !JudgeLay(piece, &lay.press.preview, key, lay.counts, true))
        return false;
    int32_t hung = -1;
    TU::OnGT([&] { hung = TypeOf(piece.actor.Get()); });
    if (hung != type) {
        TU::Fail("the host's hung poster has type %d, it was %d", hung, type);
        return false;
    }
    facts = TU::Text("the level's poster of type %d kept it on both peers as a roll, in the hand and hung again", type);
    return true;
}

bool LegTwice(std::string& facts) {
    if (!Hold(true)) return false;
    Staged one, two;
    Lay lay;
    uint32_t eid = 0;
    if (!IntoGuestHand(true, false, one) || !Aim("aim floor 100", nullptr) || !Pressed(lay) || !Held(lay.press, eid))
        return false;
    ue_wrap::CachedObjRef first = H().birth;
    if (!IntoGuestHand(true, false, two) || !Cmd("second")) return false;
    H().birth = first;
    Laid piece;
    if (!Hold(false) || !Laid_(lay, piece) || !JudgeLay(piece, &lay.press.preview, one.key, lay.counts, false) ||
        !Cmd("holds " + Hex(two.key)) || !Cmd("empty"))
        return false;
    facts = "the second press was swallowed and its roll kept, the first roll is laid";
    return true;
}

// The guest's let-go of its dropped roll has ended on the host, whose copy simulates alone and may be moved or gripped.
bool RollFree(uint32_t eid) {
    if (TU::Poll("the roll at rest on the host", kStepS, [&] {
            void* const dropped = PropActor(eid);
            return dropped && !coop::prop_drive_host::IsDriven(dropped) && E::IsActorRootSimulatingPhysics(dropped);
        }))
        return true;
    TU::Invalid("the dropped roll never came to rest on the host");
    return false;
}

bool LegFar(std::string& facts) {
    if (!Hold(true)) return false;
    Staged roll;
    Lay lay;
    uint32_t eid = 0;
    if (!IntoGuestHand(true, false, roll) || !Aim("aim floor 100", nullptr) || !Pressed(lay) || !Held(lay.press, eid) ||
        !RollFree(eid))
        return false;
    float away = 0.f;
    TU::OnGT([&] {
        void* const dropped = PropActor(eid);
        const FVector to = Ahead(H().feet, H().yaw + 135.f, kFarCm);
        FVector at{}, body{};
        if (dropped && E::SetActorLocation(dropped, {to.X, to.Y, to.Z + 50.f}) && E::TryGetActorLocation(dropped, at) &&
            E::TryGetActorLocation(GuestBody(), body))
            away = Dist(at, body);
    });
    if (away <= 900.f) {
        TU::Invalid("the dropped roll was not moved out of reach: %.0f uu from the guest", away);
        return false;
    }
    Laid piece;
    if (!Hold(false) || !Laid_(lay, piece) || !JudgeLay(piece, &lay.press.preview, roll.key, lay.counts, true)) return false;
    facts = TU::Text("the roll stood %.0f uu away, laid at the preview", away);
    return true;
}

bool LegTaken(std::string& facts) {
    if (!Hold(true)) return false;
    Staged roll;
    Lay lay;
    uint32_t eid = 0;
    if (!IntoGuestHand(true, false, roll) || !Aim("aim floor 100", nullptr) || !Pressed(lay) || !Held(lay.press, eid) ||
        !RollFree(eid))
        return false;
    // The host's player takes the dropped roll, by the game's own grab.
    std::optional<coop::director::AimedGrab> grab;
    TU::OnGT([&] {
        void* const me = LocalPlayer();
        void* const dropped = PropActor(eid);
        FVector here{}, floor{};
        if (dropped && E::TryGetActorLocation(me, here) && ClearFloor(here, H().yaw, 90.f, floor) &&
            E::SetActorLocation(dropped, {floor.X, floor.Y, floor.Z + 20.f}))
            grab.emplace(me, dropped);
    });
    coop::director::GrabState state = coop::director::GrabState::Working;
    if (grab && !RollFree(eid)) return false;
    if (grab) TU::Poll("the host's grab of the roll", kStepS, [&] {
        state = grab->Tick();
        return state != coop::director::GrabState::Working;
    });
    if (state != coop::director::GrabState::Grabbed) {
        TU::Invalid("the host's player could not take the roll: %hs", grab ? grab->Why() : "it was not moved to it");
        return false;
    }
    std::string lines;
    if (!Cmd("lines", lines) || !Hold(false)) return false;
    Decision d;
    if (!Decided(lay.base, d)) return false;
    if (d.laid || d.reason != static_cast<int>(coop::net::PropActReason::Held)) {
        TU::Fail("the host %hs, reason %d, expected a refusal as held", d.laid ? "laid a roll it holds" : "refused", d.reason);
        return false;
    }
    if (!Cmd("ended " + std::to_string(eid)) || !Cmd("oneline " + lines)) return false;
    std::vector<void*> now;
    if (!PieceList(true, now)) return false;
    bool gripped = false;
    TU::OnGT([&] {
        gripped = PropActor(eid) && E::IsMainPlayerGrabbing(LocalPlayer(), PropActor(eid));
        if (gripped) E::ReleaseMainPlayerGrabIfHolding(LocalPlayer(), PropActor(eid));
    });
    if (now.size() != lay.before.size() || !gripped) {
        TU::Fail("the taken roll: %zu rugs from %zu, still in the host's grip %d", now.size(), lay.before.size(), gripped ? 1 : 0);
        return false;
    }
    facts = "refused as held, nothing laid, the host kept its grip, the guest got one line and its ask closed";
    return true;
}

bool LegCrate(std::string& facts) { return CrateLeg("top", facts); }

// The crate's last leg: it leaves the floor to the legs after it.
bool LegEdge(std::string& facts) {
    if (!CrateLeg("edge", facts)) return false;
    TU::OnGT([&] { E::DestroyActor(H().box.Get()); });
    H().box.Reset();
    return true;
}

bool LegWall(std::string& facts) {
    Laid piece;
    return PlainLay("aim beside", piece, facts);
}

}  // namespace coop::dev::roll_drill::detail
