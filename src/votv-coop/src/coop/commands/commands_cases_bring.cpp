// coop/commands/commands_cases_bring.cpp -- the limit on a guest's /tphere (coop/moderation/bring_limit) as the
// command answers it, which brings ask the host's test of the caller's place and what its refusals say, the order of
// that test's refusals over a fake level (coop/player/firm_ground), and the reason a moderation command passes on
// (ReasonText): the name filter's and nothing else. Fake ports with a clock the cases set. Called from RunSelftest.

#include "coop/commands/command_dispatcher.h"
#include "coop/commands/command_registry.h"
#include "coop/commands/commands_selftest.h"
#include "coop/commands/moderation_commands.h"
#include "coop/moderation/bring_limit.h"
#include "coop/player/firm_ground.h"
#include "coop/player/level_visit.h"  // kVisitFloorZ

#include <string>
#include <string_view>
#include <vector>

namespace coop::commands {
namespace {

using coop::moderation::ModResult;
using coop::moderation::PlayerToken;

struct Got {
    long long now = 1000;
    ModResult teleport = ModResult::Done;
    int teleports = 0;
    bool guestsClaim = false;  // what the last teleport asked about its destination
    std::string reason;
};

Got& G() {
    static Got got;
    return got;
}

std::string Id(char c) { return std::string(32, c); }

moderation::Ports MakePorts() {
    moderation::Ports p;
    p.kick = [](const PlayerToken&, const char* reason, const char*) {
        G().reason = reason;
        return ModResult::Done;
    };
    p.teleport = [](const coop::moderation::TeleportEnd&, const coop::moderation::TeleportEnd& dest) {
        ++G().teleports;
        G().guestsClaim = dest.guestsClaim;
        return G().teleport;
    };
    p.hosted = [] { return true; };
    p.cheatsOn = [](const char*) { return true; };
    p.now = [] { return G().now; };
    p.notify = [](const Caller&, std::string_view) {};
    return p;
}

// The host, Bob, Cy and Dee.
std::vector<PlayerView> Seated() {
    std::vector<PlayerView> out;
    const char* const nicks[] = {"Host", "Bob", "Cy", "Dee"};
    for (int slot = 0; slot < 4; ++slot) {
        PlayerView v;
        v.slot = slot;
        v.playerNo = static_cast<unsigned>(slot + 1);
        v.nick = nicks[slot];
        v.playerId = Id(static_cast<char>('a' + slot));
        v.generation = static_cast<uint32_t>(slot + 4);
        v.worldReady = true;
        out.push_back(std::move(v));
    }
    return out;
}

Policy AllHeld() {
    Policy p;
    p.check = [](const Caller&, std::string_view, bool) { return true; };
    p.isExplicit = [](std::string_view, std::string_view) { return false; };
    p.guarded = [](std::string_view) { return false; };
    return p;
}

// `line` at second `now`: its first reply.
std::string At(const Registry& reg, long long now, const Caller& who, const std::string& line) {
    G().now = now;
    G().teleports = 0;
    const DispatchResult r = Dispatch(reg, who, line, Seated(), AllHeld());
    return r.replies.empty() ? std::string() : r.replies[0];
}

namespace FG = coop::firm_ground;

// A level that answers one drop, and counts how often it is asked and about what.
struct Level {
    FG::Drop answer;
    int asked = 0;
    ue_wrap::FVector centre{};
    float half = 0.f, down = 0.f;
};

FG::Drop Asked(void* ctx, const ue_wrap::FVector& centre, float halfCm, float downCm) {
    Level& l = *static_cast<Level*>(ctx);
    ++l.asked;
    l.centre = centre;
    l.half = halfCm;
    l.down = downCm;
    return l.answer;
}

// The rule for a claim at height `z` of a capsule `half` tall, over a level where a body falls as `answer` says.
FG::Refusal Ruled(Level& l, FG::Drop answer, bool seated, float z, float half, ue_wrap::FVector* stand) {
    l.answer = answer;
    l.asked = 0;
    return FG::Judge(seated, {10.f, 20.f, z}, half, 85.f, &Asked, &l, stand);
}

void FirmGroundCases(Checker& check) {
    Level l;
    ue_wrap::FVector stand{};
    const auto falls = [](float cm) { return FG::Drop{true, false, true, cm}; };
    check(Ruled(l, falls(30.f), true, -40000.f, 85.f, &stand) == FG::Refusal::Seated && l.asked == 0,
          "floor: a seated caller is refused first, and the level is not asked");
    check(Ruled(l, falls(30.f), false, coop::level_visit::kVisitFloorZ - 1.f, 85.f, &stand) == FG::Refusal::OtherMap && l.asked == 0,
          "floor: below the visited maps' line is refused before the level is asked");
    check(Ruled(l, {}, false, 1085.f, 85.f, &stand) == FG::Refusal::Untraced, "floor: a level that cannot be asked is refused");
    check(Ruled(l, falls(30.f), false, 1085.f, 0.f, &stand) == FG::Refusal::Untraced && l.asked == 0,
          "floor: a caller whose height did not read is refused, and the level is not asked");
    check(Ruled(l, {true, false, false, 0.f}, false, 1085.f, 85.f, &stand) == FG::Refusal::InAir,
          "floor: a body that lands nowhere is in the air");
    check(l.asked == 1 && l.centre.Z - l.half == 1030.f && l.centre.Z + l.half == 1165.f && l.down == 330.f,
          "floor: the body reaches from 30 over the feet to 5 under the head, and goes down to 300 under the feet");
    check(Ruled(l, {true, true, false, 0.f}, false, 1085.f, 85.f, &stand) == FG::Refusal::Inside && stand.Z == 0.f,
          "floor: a body that starts in a solid is inside something, and no place is given");
    check(Ruled(l, falls(30.f), false, 1085.f, 85.f, &stand) == FG::Refusal::None && stand.Z == 1085.f,
          "floor: on the ground the place is the claim's own");
    check(Ruled(l, falls(5.f), false, 1085.f, 85.f, &stand) == FG::Refusal::None && stand.Z == 1110.f,
          "floor: on a step 25 over the feet the player stands on the step");
    check(Ruled(l, falls(245.f), false, 1300.f, 85.f, &stand) == FG::Refusal::None && stand.Z == 1085.f && stand.X == 10.f &&
              stand.Y == 20.f,
          "floor: the player is put on the floor found, not at the claimed height");
    check(Ruled(l, falls(30.f), false, 1030.f, 30.f, &stand) == FG::Refusal::None && stand.Z == 1085.f,
          "floor: a crouched claim stands on its own feet, and the player is put down standing");
    check(l.centre.Z + l.half == 1165.f, "floor: a crouched claim is asked for the room of a standing body");
}

}  // namespace

void BringCases(Checker& check) {
    FirmGroundCases(check);
    coop::moderation::bring_limit::OnDisconnect();
    G() = Got{};
    Registry reg;
    check(moderation::Register(reg, MakePorts()), "bring: the moderation roots register");
    const Caller console{0, 0, true};
    Caller bob{1, 5, false};
    bob.playerId = Id('b');
    Caller dee{3, 7, false};
    dee.playerId = Id('d');
    const std::string done = "Teleported Cy to you.";

    check(At(reg, 1000, bob, "tphere Cy") == done && G().teleports == 1, "bring: a guest brings a player");
    check(At(reg, 1000, dee, "tphere Cy") == "Cy was brought to somebody 0 s ago. Wait 30 s." && G().teleports == 0,
          "bring: another guest waits for the same target, from the first second");
    check(At(reg, 1029, bob, "tphere Cy") == "Cy was brought to somebody 29 s ago. Wait 1 s." && G().teleports == 0,
          "bring: still at 29 s");
    check(At(reg, 1029, bob, "tphere Dee") == "Teleported Dee to you.", "bring: another target is not held back");
    check(At(reg, 1030, dee, "tphere Cy") == done && G().teleports == 1, "bring: at 30 s again");
    check(At(reg, 1040, console, "tphere Cy") == done, "bring: the host has no limit");
    check(At(reg, 1045, bob, "tphere Cy") == "Cy was brought to somebody 15 s ago. Wait 15 s.",
          "bring: and the host's brings are not counted");
    G().teleport = ModResult::Seated;
    At(reg, 2000, bob, "tphere Cy");
    G().teleport = ModResult::Done;
    check(At(reg, 2000, dee, "tphere Cy") == done, "bring: one that did not happen counts for nothing");
    coop::moderation::bring_limit::OnDisconnect();
    check(At(reg, 2001, bob, "tphere Cy") == done, "bring: a session's end forgets");

    // A guest's place is judged and no other: the host's bring and a /tp ask for no floor.
    coop::moderation::bring_limit::OnDisconnect();
    check(At(reg, 2500, bob, "tphere Cy") == done && G().guestsClaim, "bring: a guest's place is judged");
    check(At(reg, 2500, console, "tphere Cy") == done && !G().guestsClaim, "bring: the host's place is not");
    At(reg, 2500, bob, "tp Cy");
    check(G().teleports == 1 && !G().guestsClaim, "bring: nor is the place a /tp goes to");
    coop::moderation::bring_limit::OnDisconnect();
    G().teleport = ModResult::NoFirmGround;
    check(At(reg, 2600, bob, "tphere Cy") == "You are not on open, firm ground: nobody was brought.",
          "bring: a place that is no firm ground is said");
    G().teleport = ModResult::CallerSeated;
    check(At(reg, 2600, bob, "tphere Cy") == "Get out first: nobody was brought into a vehicle.",
          "bring: a seated caller is said");
    G().teleport = ModResult::Done;
    check(At(reg, 2600, bob, "tphere Cy") == done, "bring: a refused place starts no limit");

    // The reason: what a name may not hold is dropped, the letters of a right-to-left language stay.
    At(reg, 3000, console, "kick Cy a\xE2\x80\xAE" "b\xE2\x80\x8F" "c\xE2\x80\x8D" "d");
    check(G().reason == "abcd", "reason: an override, a mark and a joiner are dropped");
    At(reg, 3000, console, "kick Cy \xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D");
    check(G().reason == "\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D", "reason: the letters of a right-to-left language stay");
    At(reg, 3000, console, "kick Cy \xE2\x80\xAE\xE2\x80\x8B");
    check(G().reason.empty(), "reason: one of nothing but hidden characters is no reason");

    coop::moderation::bring_limit::OnDisconnect();
    G() = Got{};
}

}  // namespace coop::commands
