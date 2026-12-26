// coop/dev/server_skin_drill_host.cpp -- the server skin drill's host (coop/dev/server_skin_drill.h): the steps of each
// arm, what the host reads of its own offer, and the verdict.

#include "own_skin_drill_detail.h"  // the folder read, this player's body
#include "server_skin_drill_detail.h"
#include "drill_creature_stage.h"  // the peers stood ready, frames waited (src-local)
#include "drill_turns.h"           // the verdict and the two-peer turns (src-local)

#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/content_fetch/fetch_types.h"
#include "coop/content_policy/host_list.h"
#include "coop/dev/server_skin_red.h"
#include "coop/net/session.h"
#include "coop/player/local_body.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/skin_registry.h"
#include "coop/server_skins/server_skins.h"

namespace coop::dev::server_skin_drill {
namespace {

namespace CF  = coop::content_fetch;
namespace LB  = coop::local_body;
namespace OS  = coop::dev::own_skin_drill;
namespace PS  = harness::autotest::peer_signal;
namespace Red = coop::dev::server_skin_red;
namespace SS  = coop::server_skins;
namespace ST  = coop::dev::drill_stage;
namespace TU  = coop::dev::drill_turns;

coop::net::Session& S() { return harness::session_runtime::Session(); }

// Whether the host gives out the file of the skin `name` now. Game thread.
bool Gives(const std::string& name) {
    CF::Id id{};
    return SS::dev::HostEntry(id) && coop::skins::FileSkinName(id) == name;
}

bool Offered(const std::string& name) {
    if (TU::Poll("the host to give the file out", 180, [&] { return Gives(name); })) return true;
    TU::Invalid("the host never gave the drill's file out");
    return false;
}

void Pick(const std::string& name) {
    TU::OnGT([&] { LB::RequestSkin(name); });
}

// The host stands in the world with the file `as` listed and worn from boot; `name` is its skin.
bool Wearing(const std::string& as, std::string& name) {
    TU::StepIs("stage");
    if (!ST::HostUp() || !OS::Listed(as, name)) return false;
    std::string pick;
    TU::OnGT([&] { pick = LB::LocalSkinName(); });
    if (pick == name) return true;
    TU::Invalid("the host did not start with the drill's file picked");
    return false;
}

// One command answered ok, as a step of its own.
bool Step(const char* step, const std::string& command, int seconds) {
    TU::StepIs(step);
    if (!TU::Asked(command, seconds)) return false;
    TU::StepPassed();
    return true;
}

bool ArmYes() {
    std::string a, b;
    if (!Wearing("sv_a", a) || !OS::Listed("sv_b", b) || !ST::GuestAlive()) return false;
    TU::StepIs("window");
    if (!TU::Asked("window " + a, 900)) return false;
    uint32_t shared = 0, adult = 0;
    bool gives = false;
    TU::OnGT([&] {
        shared = SS::dev::SaidShared();
        adult = SS::dev::SaidAdult();
        gives = Gives(a);
    });
    if (shared != 1 || adult != 0 || !gives) {
        TU::Fail("'Guests can download the skin file you wear' was said %u times, not once, the adult line %u times, and the "
                 "file worn is%hs given out", shared, adult, gives ? "" : " not");
        return false;
    }
    TU::StepPassed();

    TU::StepIs("second-file");
    Pick(b);
    if (!Offered(b) || !TU::Asked("line " + b, 300)) return false;
    TU::StepPassed();
    if (!Step("players-page", "again " + b, 600)) return false;

    TU::StepIs("taken-off");
    Pick(kShipped);
    if (!TU::Asked(std::string("shipped ") + kShipped, 300)) return false;
    TU::StepPassed();

    TU::StepIs("alone");
    bool kicked = false;
    TU::OnGT([&] { kicked = S().Kick(1, coop::net::EndReason::KickedByHost, "the server skin drill's guest leaves"); });
    if (!kicked || !TU::Poll("the guest to leave", 600, [] { return !S().IsSlotWorldReady(1) && !S().AnyWorldReadyPeer(); })) {
        TU::Invalid("the guest never left");
        return false;
    }
    Pick(b);
    if (!OS::WaitWorn(b) || !Offered(b)) return false;
    TU::StepPassed();
    return true;
}

bool ArmNo() {
    std::string a;
    if (!Wearing("sv_a", a) || !ST::GuestAlive()) return false;
    return Step("guest-wears-it", "own " + a, 300) && Step("says-no", "no " + a, 900);
}

bool ArmFolder() {
    std::string a;
    if (!Wearing("sv_a", a) || !ST::GuestAlive()) return false;
    if (!Step("guest-holds-it", "folder " + a, 300) || !Step("held", "held " + a, 900)) return false;
    TU::OnGT([] { Red::Set(Red::Arm::HoldServe, false); });
    return Step("released", "released " + a, 600);
}

bool ArmAdult() {
    std::string a;
    if (!Wearing("sv_a", a) || !ST::GuestAlive()) return false;
    TU::StepIs("no-row");
    bool gives = false;
    if (!TU::Poll("the adult line", 180, [&] {
            gives = Gives(a);
            return gives || SS::dev::SaidAdult() == 1;
        })) {
        TU::Invalid("'adult skins are not shared yet' was never said");
        return false;
    }
    uint32_t shared = 0;
    TU::OnGT([&] {
        gives = Gives(a);
        shared = SS::dev::SaidShared();
    });
    if (gives || shared != 0) {
        TU::Fail("the host gives out its adult file (%d), or says guests can download it (%u)", gives ? 1 : 0, shared);
        return false;
    }
    if (!TU::Asked("backup " + a, 600)) return false;
    TU::StepPassed();

    // A row the host would not send, forged: the guest must refuse the file for the mark it carries itself.
    TU::StepIs("forged-row");
    TU::OnGT([] { Red::Set(Red::Arm::ListAdult, true); });
    Pick(a);
    if (!Offered(a) || !TU::Asked("adult " + a, 600)) return false;
    TU::StepPassed();
    return true;
}

bool ArmPrivate() {
    std::string a, b;
    if (!Wearing("sv_a", a) || !OS::Listed("sv_b", b) || !ST::GuestAlive() || !Offered(a)) return false;
    if (!Step("worn-file", "held-file " + a, 600)) return false;
    std::array<uint8_t, 32> id{};
    uint32_t bytes = 0;
    if (!IdOfFile("sv_b", id, bytes)) {
        TU::Invalid("the file not worn cannot be read");
        return false;
    }
    std::string hex;
    for (const uint8_t byte : id) hex += TU::Text("%02x", byte);
    if (!Step("unworn-file", TU::Text("want %s %u", hex.c_str(), bytes), 600)) return false;

    TU::StepIs("forged-record");
    coop::net::SkinRecord honest;
    TU::OnGT([&] { honest = coop::roster_ledger::Get(1).record; });
    if (honest.tag == coop::net::kSkinTagOwn || honest.tag == coop::net::kSkinTagServer) {
        TU::Invalid("the guest's record already names a skin file before the forgery (tag %u)", honest.tag);
        return false;
    }
    if (!TU::Asked("forge " + hex, 120)) return false;
    coop::net::SkinRecord held;
    if (!TU::Poll("the forged record", 120, [&] {
            held = coop::roster_ledger::Get(1).record;
            return !(held == honest);
        })) {
        TU::Invalid("the forged record never changed the ledger");
        return false;
    }
    if (held.tag != coop::net::kSkinTagOwn || !held.value.empty()) {
        TU::Fail("the ledger holds tag %u and %zu bytes for a guest that named a server skin", held.tag, held.value.size());
        return false;
    }
    TU::StepPassed();
    return true;
}

bool ArmJoin() {
    std::string a;
    if (!Wearing("sv_a", a)) return false;
    TU::StepIs("held-walk");
    // The join replay owes the joiner the word in the call that marks its world ready; the frames after it give the word
    // its chance to leave.
    if (!TU::Poll("the guest's world", 900, [] { return S().IsSlotWorldReady(1); }) || !ST::Frames(30)) {
        TU::Invalid("the guest's world never stood, or no frames were presented");
        return false;
    }
    bool owed = false;
    TU::OnGT([&] { owed = coop::content_policy::host_list::Owes(1); });
    if (!owed) {
        TU::Fail("the joiner was told that the list is whole while the host's pick was not judged");
        return false;
    }
    TU::OnGT([] { Red::Set(Red::Arm::HoldWalk, false); });
    if (!Offered(a) || !ST::GuestAlive()) return false;
    TU::StepPassed();
    if (!Step("window", "window " + a, 900)) return false;

    TU::StepIs("rejoin");
    if (!TU::Asked("rejoin", 60)) return false;
    if (!TU::Poll("the guest to leave", 600, [] { return !S().IsSlotWorldReady(1); })) {
        TU::Invalid("the guest never left");
        return false;
    }
    if (!ST::GuestAlive() || !TU::Asked("window " + a, 900)) return false;
    TU::StepPassed();
    return true;
}

}  // namespace

void RunHost() {
    const bool met = PS::Begin(kTag);
    bool passed = false;
    if (met) {
        switch (ArmNow()) {
        case Arm::Yes: passed = ArmYes(); break;
        case Arm::No: passed = ArmNo(); break;
        case Arm::Folder: passed = ArmFolder(); break;
        case Arm::Adult: passed = ArmAdult(); break;
        case Arm::Private: passed = ArmPrivate(); break;
        case Arm::Join: passed = ArmJoin(); break;
        case Arm::Off: break;
        }
    }
    // The guest lets its files go when told. A pass waits for that, since the run ends at the verdict; the guest of the
    // yes arm has left by then and put no file there.
    if (passed && ArmNow() != Arm::Yes) passed = TU::Asked("restore", 60);
    else if (met && !passed) TU::Send("restore");
    Restore();
    if (passed) TU::PassAll();
}

}  // namespace coop::dev::server_skin_drill
