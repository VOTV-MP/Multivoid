// coop/dev/births_drill_host.cpp -- the creature births drill's host: it raises each step's body, counts what his game
// bore, and says the only verdict. See coop/dev/births_drill.h. Every wait ends on an event; a bound only says INVALID.

#include "births_drill_internal.h"  // what the halves share (src-local)

#include "harness/session_runtime.h"

#include "coop/cheats/cheat_request.h"  // AnsweredFor
#include "coop/commands/command_sync.h"
#include "coop/world/shared_births.h"  // RefusalTotal: the host alone is never refused
#include "coop/creatures/npc_sync.h"        // IsInstalled: the enrolment is up
#include "coop/creatures/npc_world_enum.h"  // DrainPendingExSpawns: the element, in the body's task
#include "coop/dev/births_red.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/set_clock.h"
#include "coop/dev/spawn_npc.h"
#include "coop/element/registry.h"
#include "coop/net/session.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/object_index.h"
#include "ue_wrap/engine/engine_pawn.h"
#include "ue_wrap/world/skysphere.h"

#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>

namespace coop::dev::births_drill::detail {
namespace {

namespace CB = coop::shared_births;
namespace PS = harness::autotest::peer_signal;
namespace PL = coop::players;
namespace DM = coop::dev::drill_marker;
namespace G = coop::permissions::grants;
using TU::Answer;
using TU::Fail;
using TU::Invalid;
using TU::OnGT;
using TU::Poll;
using ue_wrap::FVector;

const char* const kSteps[] = {"kept", "loading", "krampus", "slithers", "follower", "egg", "treehouse",
                              "hound", "toolgun", "fireball", "toolactor", "ownfire", "tv", "thief", "rejoin"};

std::vector<Kind> g_born;  // the kinds the host bore in front of the guest, for the rejoin
uint32_t g_markers = 0;    // markers sent
uint32_t g_keptEid[2] = {0, 0};  // the kerfur's and the follower's
uint32_t g_deerEid = 0;

coop::net::Session& Session() { return harness::session_runtime::Session(); }
std::string Num(uint32_t n) { return std::to_string(n); }
uint32_t EidOf(void* actor) {
    const auto eid = coop::element::Registry::Get().EidForActor(actor);
    return eid == coop::element::kInvalidId ? 0u : static_cast<uint32_t>(eid);
}
void Remember(Kind kind) {
    for (const Kind k : g_born)
        if (k == kind) return;
    g_born.push_back(kind);
}

void* Puppet() {
    coop::RemotePlayer* const rp = PL::Registry::Get().Puppet(1);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

bool HostUp() {
    if (!Poll("the host's player and a settled world", 600, [] {
            return Me() && coop::npc_sync::IsInstalled() && coop::host_world_settle::Settled() &&
                   ue_wrap::object_index::IsSeeded() && ue_wrap::object_index::Backlog() == 0;
        })) {
        Invalid("the host's world never settled");
        return false;
    }
    return true;
}

bool GuestAlive(const char* what, int seconds) {
    if (Poll(what, seconds, [] {
            return Session().IsSlotWorldReady(1) && PL::Registry::Get().LifeOf(1) == PL::PuppetLife::Alive && Puppet();
        }))
        return true;
    Invalid("no live puppet of the guest: %hs", what);
    return false;
}

// The host's player is kept alive while the guest works: the steps bear hostile creatures.
void KeepWell() { OnGT([] { TU::Heal(); }); }

// Asked, with the host kept well while it waits.
bool Turn(const std::string& command, int seconds) {
    std::string text;
    const Answer answer = TU::Await(TU::Send(command), seconds, text, [] { return false; }, [] { KeepWell(); });
    if (answer == Answer::Ok) return true;
    Invalid("'%hs' was answered GONE", command.c_str());
    return false;
}

bool Night() {
    bool already = false;
    OnGT([&] { already = IsNight(); });
    if (already) return true;
    // SetClock takes the displayed day, one above the day number the bodies read.
    OnGT([] { coop::dev::set_clock::SetClock(9, 22, 0); });
    if (Poll("the clock to read night, day number 8", 30, [] { return IsNight(); })) return true;
    Invalid("the clock never read a night of day 8 or later");
    return false;
}

bool Moon() {
    bool wrote = false;
    OnGT([&] {
        ue_wrap::FRotator rot{};
        float phase = 0.f;
        if (!ue_wrap::skysphere::EnsureResolved() || !ue_wrap::skysphere::ReadSky(rot, phase)) return;
        ue_wrap::skysphere::ApplySky(rot, 0.9f);
        wrote = true;
    });
    if (wrote && Poll("the moon's phase to read 0.9", 30, [] {
            ue_wrap::FRotator rot{};
            float phase = 0.f;
            return ue_wrap::skysphere::ReadSky(rot, phase) && std::fabs(phase - 0.9f) < 0.01f;
        }))
        return true;
    Invalid("the moon's phase could not be set");
    return false;
}

// The marker goes behind what the host's lane sent, and the guest judges on its receipt. Game thread.
bool SendMarker(Kind kind, uint32_t count) {
    return DM::Send(Session(), DM::Tag::kBirths, (static_cast<uint32_t>(kind) << 16) | count);
}

// The guest's judgement on a marker already sent, by `verb`.
bool OnMarker(const char* verb, Kind kind, bool sent, const char* more = "") {
    if (!sent) {
        Invalid("the drill marker did not send");
        return false;
    }
    return Turn(std::string(verb) + " " + Num(++g_markers) + " " + Num(static_cast<uint32_t>(kind)) + more, 180);
}

// `own`: the class is one each player bears for himself, so the guest's are not copies.
bool Judged(Kind kind, uint32_t count, bool own) {
    bool sent = false;
    OnGT([&] { sent = SendMarker(kind, count); });
    return OnMarker("judge", kind, sent, own ? " own" : " copies");
}

// The guest takes its count of `kinds`; `body` runs on the host, a rolled one again until it bore one, at most 200
// calls in one tick; the host drains his enrolment and the guest judges the count.
template <class Body>
bool Born(std::initializer_list<Kind> kinds, bool rolled, Body body) {
    const std::vector<Kind> list(kinds);
    std::string snap = "snap";
    for (const Kind k : list) snap += " " + Num(static_cast<uint32_t>(k));
    if (!Turn(snap, 120)) return false;
    Kind born = list.front();
    uint32_t count = 0;
    bool ran = false;
    uint32_t refused = 0;
    OnGT([&] {
        const uint32_t was = coop::shared_births::RefusalTotal();
        std::vector<Seen> before;
        for (const Kind k : list) {
            Load(k);
            before.push_back(Live(k));
        }
        {
            coop::dev::births_red::InStep step;  // red `host`: what is born here is left out of the enrolment
            for (int i = 0; i < (rolled ? 200 : 1); ++i) {
                ran = body();
                if (!ran) break;
                bool any = false;
                for (size_t k = 0; k < list.size(); ++k) any = any || !NewSince(list[k], before[k]).empty();
                if (any) break;
            }
        }
        refused = coop::shared_births::RefusalTotal() - was;
        coop::npc_world_enum::DrainPendingExSpawns();
        for (size_t k = 0; k < list.size() && count == 0; ++k) {
            count = static_cast<uint32_t>(NewSince(list[k], before[k]).size());
            born = list[k];
        }
    });
    if (!ran) {
        Invalid("the step's body did not run");
        return false;
    }
    if (refused != 0) {
        Fail("the host was refused a creature of his own game");
        return false;
    }
    if (count == 0) {
        Invalid("the host bore none");
        return false;
    }
    UE_LOGI("births: the host bore %u of '%ls'", count, ClassName(born));
    Remember(born);
    return Judged(born, count, false);
}

// ---- before the guest is in ----

bool StandKept() {
    TU::StepIs("kept");
    bool late = false, up = false;
    uint32_t eids[2] = {0, 0};
    OnGT([&] {
        late = Session().IsSlotConnected(1);
        if (late || !Load(Kind::Kerfur) || !Load(Kind::Follower)) return;
        FVector kerfurAt{}, triggerAt{};
        if (!Near(800.f, 0.f, kerfurAt) || !Near(2000.f, 90.f, triggerAt)) return;
        void* const kerfur = coop::dev::spawn_npc::SpawnAt(ClassName(Kind::Kerfur), kerfurAt);
        const Seen before = Live(Kind::Follower);
        void* const trigger = Stand(L"trigger_spawnFollowingArir_C", triggerAt);
        if (!kerfur || !trigger || !RunFollowerTrigger(trigger)) return;
        ue_wrap::engine::DestroyActor(trigger);  // it is not left to be saved or walked into
        coop::npc_world_enum::DrainPendingExSpawns();
        const std::vector<void*> followers = NewSince(Kind::Follower, before);
        if (followers.size() != 1) return;
        eids[0] = EidOf(kerfur);
        eids[1] = EidOf(followers.front());
        up = true;
    });
    if (late) {
        Invalid("the guest was already seated when the kept creatures stood (the rig's --client-after)");
        return false;
    }
    if (!up) {
        Invalid("the kerfur or the follower could not be stood");
        return false;
    }
    if (!eids[0] || !eids[1]) {
        Fail("the host did not enrol his own %hs", eids[0] ? "follower" : "kerfur");
        return false;
    }
    g_keptEid[0] = eids[0];
    g_keptEid[1] = eids[1];
    Remember(Kind::Kerfur);
    Remember(Kind::Follower);
    UE_LOGI("births: the kept creatures stand");
    return true;
}

bool BearLoading() {
    TU::StepIs("loading");
    bool late = false, up = false;
    const bool seen = Poll("the guest seated and still loading", 900, [&] {
        if (!Session().IsSlotConnected(1)) return false;
        late = Session().IsSlotWorldReady(1);
        FVector at{};
        if (late || !Load(Kind::Deer) || !Near(12000.f, 135.f, at)) return true;  // the host near it would end it
        void* const deer = coop::dev::spawn_npc::SpawnAt(ClassName(Kind::Deer), at);
        coop::npc_world_enum::DrainPendingExSpawns();
        g_deerEid = deer ? EidOf(deer) : 0u;
        up = deer != nullptr;
        return true;
    });
    if (!seen || late || !up) {
        Invalid(late ? "the guest was world-ready before the deer" : "no deer was born while the guest loaded");
        return false;
    }
    if (!g_deerEid) {
        Fail("the host did not enrol his own deer");
        return false;
    }
    Remember(Kind::Deer);
    UE_LOGI("births: the deer was born while the guest loaded, eid %u", g_deerEid);
    return true;
}

// ---- the steps ----

bool Loading() {
    uint32_t total = 0;
    bool stands = false;
    OnGT([&] {
        stands = coop::element::LiveActorOfType(static_cast<coop::element::ElementId>(g_deerEid),
                                                coop::element::ElementType::Npc) != nullptr;
        total = Alive(Kind::Deer);
    });
    if (!stands) {
        Invalid("the host's deer ended before the guest was judged");
        return false;
    }
    return Turn("copy " + Num(static_cast<uint32_t>(Kind::Deer)) + " " + Num(g_deerEid) + " " + Num(total), 180);
}

bool Krampus() {
    if (!Night()) return false;  // day 8: past the tree's day 4
    float asleep = 1.f;
    OnGT([&] { ue_wrap::vitals::Read(ue_wrap::vitals::Field::Sleeping, &asleep); });
    if (asleep != 0.f) {
        Invalid("the gamemode reads asleep, and the tree bears nothing then");
        return false;
    }
    return Born({Kind::Krampus}, false, [] {
               FVector at{};
               void* const tree = Near(3000.f, 180.f, at) ? Stand(L"prop_xmastree_C", at) : nullptr;
               return tree && SpawnKrampus(tree);
           }) &&
           Turn("own krampus", 180);
}

bool Slithers() {
    if (!Night() || !Moon()) return false;
    void* spawner = nullptr;
    OnGT([&] { spawner = Instance(L"goreSlithersSpawner_C"); });
    if (!spawner) {
        Invalid("no gore slithers spawner in this world");
        return false;
    }
    return Born({Kind::Slither}, true, [] {
               void* const one = Instance(L"goreSlithersSpawner_C");
               return one && SpawnSlithers(one);
           }) && Turn("own slithers", 180);
}

bool Follower() {
    return Born({Kind::Follower}, false, [] {
        FVector at{};
        void* const trigger = Near(2000.f, 270.f, at) ? Stand(L"trigger_spawnFollowingArir_C", at) : nullptr;
        const bool ran = trigger && RunFollowerTrigger(trigger);
        if (trigger) ue_wrap::engine::DestroyActor(trigger);
        return ran;
    });
}

bool Egg() {
    if (!Born({Kind::Antibreather}, false, [] {
            FVector at{};
            void* const egg = Near(4000.f, 45.f, at) ? Stand(L"wolfgangEggs_C", at) : nullptr;
            return egg && HitEgg(egg, Me());
        }))
        return false;
    Seen before;
    OnGT([&] { before = Live(Kind::Antibreather); });
    if (!Turn("own egg", 180)) return false;
    size_t more = 0;
    OnGT([&] { more = NewSince(Kind::Antibreather, before).size(); });
    if (more == 0) return true;
    Fail("the host has an antibreather from the guest's egg");
    return false;
}

bool Treehouse() {
    void* house = nullptr;
    bool boar = false;
    OnGT([&] {
        house = Instance(L"treehouse_C");
        FVector at{};
        if (!house || !At(house, at)) return;
        boar = Stand(L"grayboar_C", FVector{at.X + 600.f, at.Y, at.Z + 200.f}) != nullptr;
    });
    if (!house || !boar) {
        Invalid(house ? "no grayboar could be stood by the treehouse" : "no treehouse in this world");
        return false;
    }
    return Born({Kind::PigBeater, Kind::Shooter}, false, [] {
               void* const one = Instance(L"treehouse_C");
               return one && TryPigShooter(one);
           }) &&
           Turn("own treehouse", 180);
}

bool Hound() {
    if (!Night() || !Moon()) return false;
    void* ticker = nullptr;
    OnGT([&] { ticker = Instance(L"ticker_fossilhoundSpawner_C"); });
    if (!ticker) {
        Invalid("no fossilhound ticker in this world");
        return false;
    }
    return Born({Kind::Hound}, true, [] {
        void* const one = Instance(L"ticker_fossilhoundSpawner_C");
        return one && TickHound(one);
    });
}

// The guest's spawn tool with `kind` picked, pressed `presses` times by a guest granted the spawn menu: each press asked of
// the host and served here once. `before` is what stood here of the kind before; the served ones are left standing.
bool Presses(Kind kind, uint32_t presses, const char* command, Seen& before) {
    std::string head;
    OnGT([&] {
        const coop::roster_ledger::Row& row = coop::roster_ledger::Get(1);
        if (row.occupied()) head = "mv user #" + std::to_string(row.playerNo) + " permission ";
    });
    if (head.empty()) {
        Invalid("the guest has no roster row to grant");
        return false;
    }
    const std::string node = G::kProjected[static_cast<size_t>(G::Projected::SandboxMenu)].node;
    uint32_t answered = 0;
    const auto answeredOk = [] { return coop::cheats::AnsweredFor(1, coop::net::CheatReason::Ok); };
    const auto answeredAny = [] {
        uint32_t n = 0;
        for (int r = 0; r < static_cast<int>(coop::net::CheatReason::Count); ++r)
            n += coop::cheats::AnsweredFor(1, static_cast<coop::net::CheatReason>(r));
        return n;
    };
    uint32_t answeredBefore = 0;
    OnGT([&] {
        Load(kind);
        before = Live(kind);
        answered = answeredOk();
        answeredBefore = answeredAny();
        coop::command_sync::Submit(head + "set " + node + " true");
    });
    const bool ok = Turn(command, 180);
    // Each press asked once and each made here. All answers in, of whatever reason, the counts are final.
    const bool all = ok && Poll("the asks of the guest's spawn tool", 30,
                                [&] { return answeredAny() >= answeredBefore + presses; });
    OnGT([&] { coop::command_sync::Submit(head + "unset " + node); });
    if (!ok) return false;
    uint32_t got = 0;
    size_t more = 0;
    OnGT([&] {
        got = answeredOk() - answered;
        more = NewSince(kind, before).size();
    });
    if (!all) {
        Invalid("the host's answers to the guest's spawn tool never came");
        return false;
    }
    if (got == presses && more == presses) return true;
    Fail("%u presses of the guest's spawn tool: %u asks served and %zu '%ls' here", presses, got, more, ClassName(kind));
    return false;
}

void DestroySince(Kind kind, const Seen& before) {
    OnGT([&] {
        for (void* const one : NewSince(kind, before)) ue_wrap::engine::DestroyActor(one);
    });
}

bool ToolGun() {
    Seen before;
    const bool ok = Presses(Kind::Zombie, 2, "toolgun", before);
    DestroySince(Kind::Zombie, before);
    return ok;
}

// One press for a world actor: one here, enrolled, and one mirror made on the guest.
bool ToolActor() {
    if (!Turn("snap " + Num(static_cast<uint32_t>(Kind::Wendussy)), 120)) return false;
    Seen before;
    if (!Presses(Kind::Wendussy, 1, "toolactor", before)) return false;
    bool enrolled = false, sent = false;
    OnGT([&] {
        coop::npc_world_enum::DrainPendingExSpawns();
        const std::vector<void*> born = NewSince(Kind::Wendussy, before);
        enrolled = born.size() == 1 && HasElement(born.front());
        sent = enrolled && SendMarker(Kind::Wendussy, 1);
    });
    if (!enrolled) {
        Fail("the host did not enrol the wendussy the guest asked for");
        return false;
    }
    const bool seen = OnMarker("made", Kind::Wendussy, sent);
    DestroySince(Kind::Wendussy, before);
    return seen;
}

// A standing krampus throws on his own, and the guest would count that throw: the step's krampus stands alone, throws once
// and is taken away in the same task.
bool Fireball() {
    if (!Night()) return false;
    OnGT([] {
        for (const auto& one : Live(Kind::Krampus).live) ue_wrap::engine::DestroyActor(one.first);
    });
    if (!Turn("snap " + Num(static_cast<uint32_t>(Kind::Fireball)), 120)) return false;
    bool ran = false, enrolled = false, sent = false;
    size_t count = 0;
    OnGT([&] {
        Load(Kind::Krampus);
        Load(Kind::Fireball);
        FVector at{};
        void* const tree = Near(3000.f, 180.f, at) ? Stand(L"prop_xmastree_C", at) : nullptr;
        const Seen none = Live(Kind::Krampus);
        if (!tree || !SpawnKrampus(tree)) return;
        const std::vector<void*> stood = NewSince(Kind::Krampus, none);
        if (stood.empty()) return;
        const Seen before = Live(Kind::Fireball);
        {
            coop::dev::births_red::InStep step;  // red `host`: the fireball is left out of the enrolment
            ran = ThrowFireball(stood.front());
        }
        coop::npc_world_enum::DrainPendingExSpawns();
        const std::vector<void*> mine = NewSince(Kind::Fireball, before);
        count = mine.size();
        enrolled = count == 1 && HasElement(mine.front());
        for (void* const one : stood) ue_wrap::engine::DestroyActor(one);
        sent = enrolled && SendMarker(Kind::Fireball, 1);
    });
    if (!ran || count == 0) {
        Invalid(ran ? "the krampus threw no fireball" : "no krampus could be stood to throw");
        return false;
    }
    if (!enrolled) {
        Fail("one throw of the host's krampus left %zu fireballs here, not one enrolled", count);
        return false;
    }
    return OnMarker("made", Kind::Fireball, sent);
}

// The host's spawner leaves him one TV, of one of two classes, and the guest one copy of it and none of the other.
bool Tv() {
    const std::string kinds = Num(static_cast<uint32_t>(Kind::TvFloor)) + " " + Num(static_cast<uint32_t>(Kind::TvFloor1));
    if (!Turn("snap " + kinds, 120)) return false;
    Seen before[2];
    bool stood = false;
    OnGT([&] {
        FVector at{};
        if (!Load(Kind::TvFloor) || !Load(Kind::TvFloor1) || !Near(300.f, 0.f, at)) return;
        before[0] = Live(Kind::TvFloor);
        before[1] = Live(Kind::TvFloor1);
        stood = Stand(L"prop_tvSpawner_C", at) != nullptr;
    });
    std::vector<void*> born[2];
    if (!stood || !Poll("the host's TV with its element", 30, [&] {
            born[0] = NewSince(Kind::TvFloor, before[0]);
            born[1] = NewSince(Kind::TvFloor1, before[1]);
            const std::vector<void*>& one = born[0].empty() ? born[1] : born[0];
            return !one.empty() && HasElement(one.front());
        })) {
        Invalid(stood ? "the host's spawner made no TV" : "no TV spawner could be stood");
        return false;
    }
    if (born[0].size() + born[1].size() != 1) {
        Fail("the host's spawner made %zu TVs", born[0].size() + born[1].size());
        return false;
    }
    const Kind kind = born[0].empty() ? Kind::TvFloor1 : Kind::TvFloor;
    const bool ok = Turn("tv " + Num(static_cast<uint32_t>(kind)), 120) && Turn("own tv", 120);
    // The guest's own spawner is this step's too: nothing of it may reach the host.
    size_t now = 0;
    OnGT([&] {
        now = NewSince(Kind::TvFloor, before[0]).size() + NewSince(Kind::TvFloor1, before[1]).size();
        for (const std::vector<void*>& list : born)
            for (void* const one : list) ue_wrap::engine::DestroyActor(one);
    });
    if (ok && now != 1) Fail("the host has %zu TVs after the guest's own spawner", now);
    return ok && now == 1;
}

bool Thief() {
    if (!Turn("apart", 300)) return false;
    bool apart = false, unclaimed = false, stood = false;
    Seen before;
    OnGT([&] {
        FVector me{}, him{};
        if (!At(Me(), me) || !At(Puppet(), him)) return;
        apart = std::hypot(me.X - him.X, me.Y - him.Y) >= 7000.f;
        unclaimed = SlapperFree();
        if (!apart || !unclaimed || !Load(Kind::Slapper)) return;
        before = Live(Kind::Slapper);
        stood = StandThief(him);
    });
    if (!stood) {
        Invalid(!apart ? "the two players do not stand 70 m apart"
                : !unclaimed ? "the host's gamemode already counts a slapper or a boar invasion"
                        : "the host's pillow could not be stood");
        return false;
    }
    // The guest's answer is read while the host waits for his own slapper: a FAIL there is said at once.
    const int asked = TU::Send("thief");
    const uint32_t refusedBefore = CB::RefusalsOf(ClassName(Kind::Slapper));
    std::string text;
    bool came = false, refused = false;
    for (int i = 0; i < 900 && !came; ++i) {
        Answer answer = Answer::Ok;
        if (TU::ReadAnswer(asked, text, answer) && answer != Answer::Ok) return false;
        OnGT([&] {
            TU::Heal();
            came = !NewSince(Kind::Slapper, before).empty();
            refused = CB::RefusalsOf(ClassName(Kind::Slapper)) != refusedBefore;
        });
        if (refused) {
            Fail("the host was refused his own slapper");
            return false;
        }
        if (!came) ::Sleep(100);
    }
    if (!came) {
        Invalid("no slapper came to the host's pillow");
        return false;
    }
    if (TU::Await(asked, 180, text, [] { return false; }, [] { KeepWell(); }) != Answer::Ok) return false;
    size_t count = 0;
    bool enrolled = false;
    OnGT([&] {
        coop::npc_world_enum::DrainPendingExSpawns();
        const std::vector<void*> mine = NewSince(Kind::Slapper, before);
        count = mine.size();
        for (void* const one : mine) enrolled = enrolled || HasElement(one);
    });
    if (count != 1 || enrolled) {
        Fail("the host's own pillow left him %zu slappers, %hs", count, enrolled ? "one of them enrolled" : "none enrolled");
        return false;
    }
    return Judged(Kind::Slapper, 1, true);
}

bool Rejoin() {
    if (!Turn("rejoin", 60)) return false;
    if (!Poll("the guest to leave", 300, [] { return !Session().IsSlotWorldReady(1); })) {
        Invalid("the guest never left (the rig's --rejoin)");
        return false;
    }
    if (!GuestAlive("the guest back and alive (the rig's --rejoin)", 900)) return false;
    std::string counts = "counts";
    uint32_t standing = 0;
    OnGT([&] {
        for (const Kind k : g_born) {
            const uint32_t n = Bound(k);
            standing += n;
            counts += " " + Num(static_cast<uint32_t>(k)) + " " + Num(n);
            UE_LOGI("births: at the rejoin the host has %u of '%ls'", n, ClassName(k));
        }
    });
    if (standing == 0) {
        Invalid("no step before it left a creature standing");
        return false;
    }
    return Turn(counts, 240);
}

bool Run(const std::string& step) {
    if (step == "kept") return Turn("kept " + Num(g_keptEid[0]) + " " + Num(g_keptEid[1]), 180);
    if (step == "loading") return Loading();
    if (step == "krampus") return Krampus();
    if (step == "slithers") return Slithers();
    if (step == "follower") return Follower();
    if (step == "egg") return Egg();
    if (step == "treehouse") return Treehouse();
    if (step == "hound") return Hound();
    if (step == "toolgun") return ToolGun();
    if (step == "fireball") return Fireball();
    if (step == "toolactor") return ToolActor();
    if (step == "ownfire") return Turn("own fire", 180);
    if (step == "tv") return Tv();
    if (step == "thief") return Thief();
    return Rejoin();
}

// No guest: the host's own game bears as single player does.
void Alone() {
    TU::StepIs("alone");
    if (!HostUp() || !Night()) return;
    bool ran = false;
    uint32_t refused = 0;
    Seen before;
    OnGT([&] {
        Load(Kind::Krampus);
        before = Live(Kind::Krampus);
        const uint32_t was = coop::shared_births::RefusalTotal();
        FVector at{};
        void* const tree = Near(3000.f, 180.f, at) ? Stand(L"prop_xmastree_C", at) : nullptr;
        ran = tree && SpawnKrampus(tree);
        refused = coop::shared_births::RefusalTotal() - was;
        coop::npc_world_enum::DrainPendingExSpawns();
    });
    if (!ran) {
        Invalid("the tree's call did not run");
        return;
    }
    if (refused != 0) {
        Fail("the host alone was refused his tree's krampus");
        return;
    }
    // Read in a later task, after the tick that could have taken it away.
    bool lives = false;
    OnGT([&] { lives = !NewSince(Kind::Krampus, before).empty(); });
    if (!lives) {
        Invalid("the tree bore no krampus (its gates)");
        return;
    }
    TU::StepPassed();
    TU::PassAll();
}

bool Known(const std::vector<std::string>& steps) {
    for (const std::string& step : steps) {
        bool known = false;
        for (const char* const name : kSteps) known = known || step == name;
        if (!known) return false;
    }
    return !steps.empty();
}

bool Has(const std::vector<std::string>& steps, const char* name) {
    for (const std::string& step : steps)
        if (step == name) return true;
    return false;
}

}  // namespace

void RunHost(const std::string& list) {
    std::vector<std::string> steps = TU::Split(list);
    if (steps.size() == 1 && steps[0] == "alone") {
        Alone();
        return;
    }
    if (steps.size() == 1 && steps[0] == "on") steps.assign(std::begin(kSteps), std::end(kSteps));
    if (!Known(steps)) {
        coop::rig_verdict::Say(TU::Tag(), coop::rig_verdict::Outcome::Invalid,
                               "births_drill '%hs' is not off, on, alone or a list of the steps", list.c_str());
        return;
    }
    if (!PS::Begin(TU::Tag()) || !HostUp()) return;
    if (Has(steps, "kept") && !StandKept()) return;
    if (Has(steps, "loading") && !BearLoading()) return;
    if (!PS::Await(TU::HelloName().c_str(), 900) || !GuestAlive("the guest up", 300)) return;
    for (const std::string& step : steps) {
        TU::StepIs(step);
        KeepWell();
        if (!Run(step)) {
            Invalid("the step stopped with no reason said");
            return;
        }
        TU::StepPassed();
    }
    TU::PassAll();
}

}  // namespace coop::dev::births_drill::detail
