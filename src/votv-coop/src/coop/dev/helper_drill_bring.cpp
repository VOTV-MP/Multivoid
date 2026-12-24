// coop/dev/helper_drill_bring.cpp -- the bringfloor arm of coop/dev/helper_drill. The host stands at the base's bed spot
// and asks its floor test (coop/player/firm_ground) about six places; brings the second client to itself; and the first
// client, at the KPP gate, brings it back. With helper_pose_forge set the first client first claims a false place and
// must be refused, then brings at once. The second client says where each of the host's orders put it.
//
// Each step waits for an event: a reply, a chat line, a copy's place, a body come to rest. A bound only says INVALID.

#include "helper_drill_detail.h"

#include "coop/commands/command_dispatcher.h"  // kNoFirmGround
#include "coop/dev/command_drill.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/pose_forge.h"
#include "coop/net/session.h"
#include "coop/player/firm_ground.h"
#include "coop/player/level_visit.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/teleport_client.h"
#include "ue_wrap/actors/puppet.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/core/trace.h"
#include "ue_wrap/engine/engine.h"

#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

namespace coop::dev::helper_drill::detail {
namespace {

namespace DC = coop::dev::drill_chat;
namespace E = ue_wrap::engine;
namespace FG = coop::firm_ground;
namespace PN = ue_wrap::profile::name;
namespace R = ue_wrap::reflection;

constexpr const char* kG2At = "helper-g2: at ";
constexpr float kAtCm = 300.f;         // a body, or a copy, is at a spot
constexpr float kArrivedCm = 100.f;    // the second client stands where the first does
constexpr float kRoofAboveCm = 3000.f;
constexpr float kWallReachCm = 2000.f;
constexpr float kWallDepthCm = 10.f;   // past a wall's face, into it
constexpr float kHighCm = 5000.f;
constexpr float kDeepCm = 50000.f;

const ue_wrap::FVector kGate{PN::kKPPSpawnX, PN::kKPPSpawnY, PN::kKPPSpawnZ};

struct State {
    ue_wrap::FVector bed{};     // the host's spot
    ue_wrap::FVector g2Spot{};  // where the second client stood before the forged bring
    size_t moves = 0;           // the orders it had reported before the bring under way
    // The first client.
    int stage = 0;              // 1 sent to the gate, 2 stands there
    bool forged = false, claimed = false, unforged = false, brought = false;
    std::string job;            // the word its next reply is reported under
    // The second client.
    uint64_t applied = 0;
};
State g;

void* Me() { return coop::players::Registry::Get().Local(); }

float Flat(const ue_wrap::FVector& a, const ue_wrap::FVector& b) { return std::hypot(a.X - b.X, a.Y - b.Y); }
float Apart(const ue_wrap::FVector& a, const ue_wrap::FVector& b) { return std::hypot(Flat(a, b), a.Z - b.Z); }

// Where the copy of the player at `slot` stands on this machine, once a pose has placed it.
bool CopyAt(int slot, ue_wrap::FVector* at) {
    coop::RemotePlayer* p = coop::players::Registry::Get().Puppet(static_cast<uint8_t>(slot));
    return p && p->valid() && p->HasPose() && p->TryGetLocation(*at);
}

// This machine's body has come to `spot` and does not fall.
bool Settled(const ue_wrap::FVector& spot) {
    void* const me = Me();
    ue_wrap::FVector at{};
    return me && E::TryGetActorLocation(me, at) && Apart(at, spot) < kAtCm &&
           !ue_wrap::puppet::ReadCharacterIsFalling(me);
}

// The game's own teleport to a spot the game has always accepted (a bed spot, the KPP gate), as the director places.
bool Place(const ue_wrap::FVector& to) {
    return coop::teleport_client::ApplyLocally({to.X, to.Y, to.Z, 0.f, 0.f, 0.f});
}

// The orders the second client has reported.
size_t Moves(std::vector<std::string>* out = nullptr) {
    std::vector<std::string> said;
    DC::SeenRestsOf(kG2At, &said);
    const size_t n = said.size();
    if (out) out->swap(said);
    return n;
}

// What a trace met: the actor's class, the component's name and the height.
std::string Met(const ue_wrap::trace::Hit& hit) {
    char out[200];
    std::snprintf(out, sizeof(out), "%ls %ls at z=%.0f", hit.actor ? R::ClassNameOf(hit.actor).c_str() : L"-",
                  hit.component ? R::ToString(R::NameOf(hit.component)).c_str() : L"-", hit.point.Z);
    return out;
}

// The top of what roofs the bed spot: where a player's own body, let down from 30 m above it, comes to rest.
bool FindRoof(void* me, float half, ue_wrap::FVector* on) {
    void* ignore[coop::players::kMaxPeers] = {};
    const int32_t n = FG::PlayerBodies(ignore);
    const ue_wrap::FVector from{g.bed.X, g.bed.Y, g.bed.Z + kRoofAboveCm};
    ue_wrap::trace::Hit hit;
    if (!ue_wrap::trace::CapsuleDrop(me, from, E::GetActorCharacterRadius(me), half, kRoofAboveCm, ignore, n, &hit) ||
        !hit.blocked || hit.startInside)
        return false;
    *on = {from.X, from.Y, from.Z - hit.distance};
    return on->Z > g.bed.Z + 2.f * half;
}

// A point inside a wall beside the bed spot: just past the first upright face on any of eight bearings.
bool FindWall(void* me, ue_wrap::FVector* inside) {
    for (int i = 0; i < 8; ++i) {
        const float a = static_cast<float>(i) * 0.78539816f;
        const ue_wrap::FVector to{g.bed.X + std::cos(a) * kWallReachCm, g.bed.Y + std::sin(a) * kWallReachCm, g.bed.Z};
        ue_wrap::trace::Hit hit;
        if (!ue_wrap::trace::LineHitStatDyn(me, g.bed, to, &hit) || !hit.blocked || std::fabs(hit.normal.Z) > 0.2f)
            continue;
        *inside = {hit.point.X - hit.normal.X * kWallDepthCm, hit.point.Y - hit.normal.Y * kWallDepthCm, g.bed.Z};
        return true;
    }
    return false;
}

// Six places asked and logged. False when a verdict was said.
bool Measure() {
    void* const me = Me();
    ue_wrap::FVector own{}, roof{}, wall{};
    const float half = me ? E::GetActorCharacterHalfHeight(me) : 0.f;
    if (!me || !(half > 0.f) || !E::TryGetActorLocation(me, own)) {
        Invalid("the host's own body could not be read");
        return false;
    }
    if (!FindRoof(me, half, &roof)) { Invalid("no roof was found above the bed spot"); return false; }
    if (!FindWall(me, &wall)) { Invalid("no wall was found within 20 m of the bed spot"); return false; }
    struct Asked { const char* name; ue_wrap::FVector at; bool yes; };
    const Asked places[] = {
        {"own spot", own, true},
        {"the KPP gate", kGate, true},
        {"the roof above the bed", roof, true},
        {"500 m under the bed", {g.bed.X, g.bed.Y, g.bed.Z - kDeepCm}, false},
        {"50 m above the bed", {g.bed.X, g.bed.Y, g.bed.Z + kHighCm}, false},
        {"a wall's middle", wall, false},
    };
    bool gate = true;
    std::string wrong;
    for (const Asked& p : places) {
        ue_wrap::FVector stand{};
        float floorZ = std::numeric_limits<float>::quiet_NaN();
        ue_wrap::trace::Hit body;
        const FG::Refusal r = FG::FirmGround(-1, false, p.at, &stand, &floorZ, &body);
        char hit[64] = "no hit";
        if (!std::isnan(floorZ))
            std::snprintf(hit, sizeof(hit), "a hit %.0f cm under the claimed feet", p.at.Z - half - floorZ);
        UE_LOGI("%s: table: %s at (%.0f,%.0f,%.0f) -> %s, %s, expected %s", kTag, p.name, p.at.X, p.at.Y, p.at.Z,
                FG::Why(r), hit, p.yes ? "yes" : "no");
        if (body.blocked)
            UE_LOGI("%s: table: %s: the body met %s, x=%.0f y=%.0f, normal (%.2f,%.2f,%.2f)", kTag, p.name,
                    Met(body).c_str(), body.point.X, body.point.Y, body.normal.X, body.normal.Y, body.normal.Z);
        if ((r == FG::Refusal::None) == p.yes) continue;
        if (&p == &places[1]) gate = false;
        else if (wrong.empty()) wrong = std::string(p.name) + " answered: " + FG::Why(r);
    }
    if (!wrong.empty())
        Fail("the table: " + wrong);
    else if (!gate)
        Invalid("the gate says no: the level's collision is not loaded far from the host, so the rule cannot be asked "
                "there");
    return gate && wrong.empty();
}

void GoTo(int step) {
    C().step = step - 1;
    Next();
}

// The first client's bring of the second; its first reply is reported under `job`.
void Bring(const char* job) {
    g.job = job;
    C().replies.clear();
    Submit("tphere " + Number(kTarget));
}

}  // namespace

void BringHostTick(coop::net::Session& s) {
    const int step = C().step;
    if (StepTimedOut(step == 0 ? kBootMs : kStepMs)) {
        Invalid("bringfloor step " + std::to_string(step) + " did not happen");
        return;
    }
    const std::string& forge = coop::dev::pose_forge::Kind();
    std::string rest;

    switch (step) {
    case 0:  // both clients in, the first ready
        if (!s.IsSlotWorldReady(kHelper) || !s.IsSlotWorldReady(kTarget) || !Said("ready")) return;
        C().g1 = s.ProvedGuidForSlotWithToken(kHelper, Generation(kHelper));
        C().g2 = s.ProvedGuidForSlotWithToken(kTarget, Generation(kTarget));
        if (C().g1.empty() || C().g2.empty()) return;
        Restore();  // what an earlier run left
        C().replies.clear();
        Submit("mv user " + Number(kHelper) + " rights run");
        Next();
        return;
    case 1: {  // to the base
        if (!Replied(": run.") || !Me()) return;
        const coop::shelter_spot::Target bed = coop::shelter_spot::Choose(Me());
        if (bed.kind != coop::shelter_spot::Kind::Bed) { Invalid("the base has no bed spot to stand at"); return; }
        g.bed = {bed.x, bed.y, bed.z};
        if (!Place(g.bed)) { Invalid("the host could not be put at the bed spot"); return; }
        Next();
        return;
    }
    case 2:  // the measurement, then the first client to the gate
        if (!Settled(g.bed) || !Measure()) return;
        Order("stand");
        Next();
        return;
    case 3: {  // the host's own bring takes the second client to the base
        if (Said("no-gate")) { Invalid("the first client could not be put at the gate"); return; }
        ue_wrap::FVector helper{};
        if (!Said("stood") || !TargetStands() || !CopyAt(kHelper, &helper) || Apart(helper, kGate) > kAtCm) return;
        g.moves = Moves();
        C().replies.clear();
        Submit("tphere " + Number(kTarget));
        Next();
        return;
    }
    case 4: {
        ue_wrap::FVector target{}, own{};
        if (!Replied("Teleported ") || Moves() <= g.moves || !CopyAt(kTarget, &target) || !Me() ||
            !E::TryGetActorLocation(Me(), own) || Apart(target, own) > kAtCm)
            return;
        g.moves = Moves();
        if (forge == "off") {
            GoTo(7);
            return;
        }
        Order("forge");
        Next();
        return;
    }
    case 5: {  // the forged claim has reached the host's copy of the first client
        if (Said("no-forge")) { Invalid("the first client would not forge its pose"); return; }
        ue_wrap::FVector helper{};
        if (!CopyAt(kHelper, &helper)) return;
        const bool there = forge == "under" ? helper.Z < coop::level_visit::kVisitFloorZ
                                            : helper.Z > kGate.Z + kHighCm / 2.f;
        if (!there) return;
        if (!CopyAt(kTarget, &g.g2Spot)) { Invalid("the second client's copy could not be read"); return; }
        Order("claim");
        Next();
        return;
    }
    case 6: {  // refused, and the second client where it was
        if (!Said("claim-reply ", &rest)) return;
        if (rest.rfind("Teleported ", 0) == 0) {
            Fail(std::string("the forged claim was accepted: guest 2 was sent ") +
                 (forge == "under" ? "under the world" : "into the air"));
            return;
        }
        if (rest != Short(std::string(coop::commands::kNoFirmGround))) {
            Fail("the forged bring was answered: " + rest);
            return;
        }
        ue_wrap::FVector target{};
        if (!CopyAt(kTarget, &target)) { Invalid("the second client's copy could not be read"); return; }
        if (Moves() != g.moves || Apart(target, g.g2Spot) > kArrivedCm) {
            Fail("guest 2 was moved by a refused bring");
            return;
        }
        Order("unforge");
        Next();
        return;
    }
    case 7: {  // the first client's claim is its own place again: the honest bring
        ue_wrap::FVector helper{};
        if (!CopyAt(kHelper, &helper) || Apart(helper, kGate) > kAtCm) return;
        Order("bring");
        Next();
        return;
    }
    case 8:
        if (!Said("bring-reply ", &rest)) return;
        if (rest.rfind("Teleported ", 0) != 0) {
            Fail((rest.find("was brought to somebody") != std::string::npos
                      ? "a refused bring had spent the 30 s limit: "
                      : "an honest bring was refused: ") +
                 rest);
            return;
        }
        Next();
        return;
    case 9: {  // where the order put the second client, against the floor under the first
        std::vector<std::string> said;
        if (Moves(&said) <= g.moves) return;
        ue_wrap::FVector put{}, helper{}, floor{};
        if (sscanf_s(said.back().c_str(), "%f %f %f", &put.X, &put.Y, &put.Z) != 3) {
            Invalid("the second client's place did not read: " + said.back());
            return;
        }
        if (!CopyAt(kHelper, &helper) ||
            FG::FirmGround(kHelper, false, helper, &floor) != FG::Refusal::None) {
            Invalid("the first client's own place is no floor here");
            return;
        }
        const float off = Apart(put, floor);
        if (off > kArrivedCm) {
            Fail("guest 2 stands " + std::to_string(static_cast<int>(off)) + " cm from the first client's floor point");
            return;
        }
        Pass(forge == "off" ? "the floor test answered the six places, and a guest's bring put guest 2 on the floor "
                              "under the guest"
                            : "a forged claim was refused with guest 2 unmoved, and the honest bring at once put guest 2 "
                              "on the floor under the guest");
        return;
    }
    default:
        return;
    }
}

void BringHelperTick(coop::net::Session& s) {
    if (!C().ready) {
        if (!coop::dev::command_drill::ClientReady(&s)) return;
        C().ready = true;
        DC::SeenHas(kHost);  // the history starts here
        Report("ready");
    }
    if (g.stage == 0 && Ordered("stand")) {
        g.stage = 1;
        if (!Place(kGate)) Report("no-gate");
    }
    if (g.stage == 1 && Settled(kGate)) {
        g.stage = 2;
        Report("stood");
    }
    if (!g.forged && Ordered("forge")) {
        g.forged = true;
        if (!coop::dev::pose_forge::Set(true)) Report("no-forge");
    }
    if (!g.claimed && Ordered("claim")) {
        g.claimed = true;
        Bring("claim-reply ");
    }
    if (!g.unforged && Ordered("unforge")) {
        g.unforged = true;
        coop::dev::pose_forge::Set(false);
    }
    if (!g.brought && Ordered("bring")) {
        g.brought = true;
        Bring("bring-reply ");
    }
    if (!g.job.empty() && !C().replies.empty()) {
        Report(g.job + Short(C().replies.front()));
        g.job.clear();
    }
}

void BringTargetTick() {
    const uint64_t n = coop::teleport_client::HostOrdersApplied();
    if (n == g.applied) return;
    g.applied = n;
    void* const me = Me();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) return;
    char line[96];
    std::snprintf(line, sizeof(line), "%s%.0f %.0f %.0f", kG2At, at.X, at.Y, at.Z);
    DC::Say(line);
}

void BringReset() { g = State{}; }

}  // namespace coop::dev::helper_drill::detail
