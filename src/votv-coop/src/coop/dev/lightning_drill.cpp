// coop/dev/lightning_drill.cpp -- see coop/dev/lightning_drill.h.

#include "coop/dev/lightning_drill.h"

#include "drill_creature_stage.h"  // the players ready and held invincible (src-local)
#include "drill_turns.h"           // the turns and the verdict (src-local)

#include "coop/cheats/world_cheats.h"
#include "coop/commands/command_sync.h"
#include "coop/dev/drill_hand.h"
#include "coop/moderation/host_notice.h"
#include "coop/moderation/lightning.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_drop_intent.h"
#include "harness/autotest.h"  // IsClientRole
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_player_verbs.h"
#include "ue_wrap/facts/function_row.h"
#include "ue_wrap/world/lightning_strike.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

namespace coop::dev::lightning_drill {
namespace {

namespace DM = coop::dev::drill_marker;
namespace DS = coop::dev::drill_stage;
namespace E  = ue_wrap::engine;
namespace HN = coop::moderation::host_notice;
namespace LT = coop::moderation::lightning;
namespace PS = harness::autotest::peer_signal;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;
namespace TU = coop::dev::drill_turns;
namespace WCh = coop::cheats::world_cheats;
using ue_wrap::FVector;

UE_FACT_FN(kRowStrikeBeginPlay, "dev.lightning_drill", L"lightningStrike_C", L"ReceiveBeginPlay", Declared);
constexpr int kWatchTag = 0x4C475444;  // 'LGTD'

constexpr float kAtCm = 1000.f;  // a strike this near the guest is one at it
constexpr int   kGuest = 1;
constexpr int   kNests = 20;     // the notice's limit
constexpr int   kAnswerS = 30;   // the bound of an answer or an end that is on its way; past it, INVALID
constexpr int   kLayS = 300;     // the bound of the guest's twenty nests
constexpr wchar_t kNestClass[] = L"prop_birdnest_C";
constexpr wchar_t kNestPath[] = L"/Game/objects/prop_birdnest.prop_birdnest_C";

int g_struck = 0;                  // the strikes beside the guest in this world; game thread
std::vector<std::string> g_lines;  // the command replies delivered to this machine, in order; game thread
std::string g_guest;               // HOST: the guest as a command names it, `#<player number>`
std::atomic<int>  g_nests{0};      // HOST: the guest's nests accepted
std::atomic<bool> g_toldEarly{false};
std::atomic<int>  g_toldAtLast{0};
uint32_t g_toldBase = 0;

bool GuestAt(FVector& at) {
    if (harness::autotest::IsClientRole()) {
        void* const me = coop::players::Registry::Get().Local();
        return me && E::TryGetActorLocation(me, at);
    }
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(kGuest);
    return rp && rp->TryGetLocation(at);
}

void OnStrikePost(const SG::Call& c) {
    FVector at{}, guest{};
    if (!ue_wrap::lightning_strike::ReadLocation(c.object, at) || !GuestAt(guest)) return;
    if (std::hypot(at.X - guest.X, at.Y - guest.Y, at.Z - guest.Z) <= kAtCm) ++g_struck;
}

void OnReplyLine(std::string_view line) { g_lines.emplace_back(line); }

bool Watch() {
    bool on = false;
    TU::OnGT([&] {
        on = SG::WatchName(kRowStrikeBeginPlay, kWatchTag, nullptr, &OnStrikePost) &&
             coop::command_sync::AddReplyObserver(&OnReplyLine);
    });
    return on;
}

int Struck() {
    int n = 0;
    TU::OnGT([&] { n = g_struck; });
    return n;
}

// The first line that answers `command`, typed on this machine; empty when none came. A line that tells of a strike
// another ordered is not an answer.
std::string Reply(const std::string& command) {
    size_t from = 0;
    TU::OnGT([&] {
        from = g_lines.size();
        coop::command_sync::Submit(command);
    });
    std::string reply;
    TU::Poll("the answer to a command", kAnswerS, [&] {
        for (size_t i = from; i < g_lines.size(); ++i) {
            if (g_lines[i].find(" strikes ") != std::string::npos) continue;
            reply = g_lines[i];
            return true;
        }
        return false;
    });
    return reply;
}

// This machine's player held invincible and unable to fall, so the blast does not move it; or put back. Game thread.
bool Guard(bool on) {
    void* const me = coop::players::Registry::Get().Local();
    int32_t off = -1;
    uint8_t mask = 0;
    if (!me || !R::FindBoolProperty(R::ClassOf(me), L"canRagdoll", off, mask)) return false;
    uint8_t& byte = *(static_cast<uint8_t*>(me) + off);
    byte = static_cast<uint8_t>(on ? byte & ~mask : byte | mask);
    return DS::GuardSelf(on);
}

// ---- the guest ----

// One nest laid where the guest stands, by the game's own drop of what the hand holds.
bool LayNest(int i) {
    const std::wstring key = L"drillNestG" + std::to_wstring(i);
    bool ok = false;
    TU::OnGT([&] {
        ok = ue_wrap::asset_load::LoadObjectByPath(kNestPath) && !coop::hand_item::LocalHandActor() &&
             coop::dev::drill_hand::TakeIntoHandNow(L"birdnest", kNestClass, nullptr, key.c_str());
    });
    if (!ok || !TU::Poll("a nest in the hand", kAnswerS, [] {
            return coop::hand_item::LocalHandActor() && !coop::prop_drop_intent::DropWouldBeSuppressed();
        }))
        return false;
    uint32_t sent = 0;
    TU::OnGT([&] {
        void* const me = coop::players::Registry::Get().Local();
        sent = coop::prop_drop_intent::dev::IntentsSent();
        ok = me && E::InvokeMainPlayerSimulateDrop(me, false, false, true);
    });
    return ok && TU::Poll("the nest let go", kAnswerS, [&] {
        return coop::prop_drop_intent::dev::IntentsSent() > sent && !coop::hand_item::LocalHandActor();
    });
}

std::string GuestRun(int, const std::string& command) {
    std::istringstream in(command);
    std::string word;
    in >> word;
    if (word == "ready" || word == "done") {
        bool ok = false;
        TU::OnGT([&] { ok = Guard(word == "ready"); });
        return ok ? "ok" : "INVALID the guest could not be held invincible";
    }
    if (word == "count") {
        uint32_t mark = 0;
        in >> mark;
        if (!TU::AwaitMark(DM::Tag::kLightning, mark)) return "INVALID the host's marker never came";
        return "ok " + std::to_string(Struck());
    }
    if (word == "self") {
        std::string who;
        in >> who;
        const int before = Struck();
        const std::string reply = Reply("lightning " + who);
        if (reply.empty()) return "INVALID the guest's order had no answer";
        return "ok " + std::to_string(Struck() - before) + " " + reply;
    }
    if (word == "nests") {
        for (int i = 1; i <= kNests; ++i)
            if (!LayNest(i)) return TU::Text("INVALID the guest could not lay nest %d", i);
        return "ok";
    }
    return "INVALID an unknown command";
}

// ---- the host ----

// The strikes the guest has counted, behind a marker sent now.
bool GuestStruck(int& n) {
    const uint32_t mark = TU::Mark(DM::Tag::kLightning);
    std::string text;
    if (!mark || TU::Ask(TU::Text("count %u", mark), kAnswerS * 3, text) != TU::Answer::Ok) return false;
    n = std::atoi(text.c_str());
    return true;
}

// The guest's own order at itself: its answer, and the strikes it counted by the answer's arrival.
bool GuestOrders(int& struck, std::string& reply) {
    std::string text;
    if (TU::Ask("self " + g_guest, kAnswerS * 2, text) != TU::Answer::Ok) return false;
    std::istringstream in(text);
    in >> struck;
    std::getline(in >> std::ws, reply);
    return true;
}

// The host's own order and its answer; no answer is INVALID.
bool Typed(const std::string& command, std::string& reply) {
    reply = Reply(command);
    if (!reply.empty()) return true;
    TU::Invalid("'%hs' had no answer", command.c_str());
    return false;
}

bool Typed(const std::string& command) {
    std::string reply;
    return Typed(command, reply);
}

uint32_t RunsEnded() {
    uint32_t runs = 0;
    TU::OnGT([&] { runs = LT::dev::LastEnded().runs; });
    return runs;
}

// The end of the run that follows the `runs` ended so far, and the strikes it made.
bool RunEnds(uint32_t runs, int& made) {
    if (TU::Poll("the run's end", kAnswerS, [&] {
            const LT::dev::Ended e = LT::dev::LastEnded();
            made = e.struck;
            return e.runs > runs;
        }))
        return true;
    TU::Invalid("the run never ended");
    return false;
}

bool Cheats(bool on) {
    if (!Typed(on ? "set net.cheats yes" : "set net.cheats no")) return false;
    if (TU::Poll("the cheats switch", kAnswerS, [on] { return WCh::On() == on; })) return true;
    TU::Invalid("the cheats switch did not move");
    return false;
}

bool Stage(bool& cheatsWere) {
    TU::StepIs("stage");
    bool held = false;
    TU::OnGT([&] {
        held = Guard(true);
        g_guest = "#" + std::to_string(coop::roster_ledger::Get(kGuest).playerNo);
        cheatsWere = WCh::On();
    });
    if (!held) return TU::Invalid("the host could not be held invincible"), false;
    if (!TU::Asked("ready", kAnswerS)) return false;
    if (!cheatsWere && !Cheats(true)) return false;
    // Neither right stands from an earlier run.
    return Typed("mv user " + g_guest + " permission unset multivoid.lightning") &&
           Typed("mv user " + g_guest + " permission unset multivoid.dev.local.cheats");
}

bool StepStrikes() {
    TU::StepIs("strikes");
    int guestBefore = 0, guestNow = 0;
    if (!GuestStruck(guestBefore)) return false;
    const int hostBefore = Struck();
    const uint32_t runs = RunsEnded();
    std::string reply;
    if (!Typed("lightning " + g_guest + " 3", reply)) return false;
    if (reply.rfind("Striking ", 0) != 0) return TU::Fail("the order was answered '%hs'", reply.c_str()), false;
    int made = 0;
    if (!RunEnds(runs, made)) return false;
    if (made != 3) return TU::Fail("the run ended after %d of 3 strikes", made), false;
    const int hostSaw = Struck() - hostBefore;
    if (!GuestStruck(guestNow)) return false;
    if (hostSaw != 3 || guestNow - guestBefore != 3)
        return TU::Fail("beside the guest the host counted %d strikes and the guest %d, not 3", hostSaw,
                        guestNow - guestBefore),
               false;
    TU::StepPassed();
    return true;
}

bool StepRight() {
    TU::StepIs("right");
    if (!Typed("mv user " + g_guest + " permission set multivoid.dev.local.cheats true")) return false;
    const int hostBefore = Struck();
    int struck = 0;
    std::string reply;
    if (!GuestOrders(struck, reply)) return false;
    if (reply != "The host has not given you this: strike players with lightning.")
        return TU::Fail("the guest with the cheats right alone was answered '%hs'", reply.c_str()), false;
    if (struck || Struck() != hostBefore) return TU::Fail("a refused order made a strike"), false;
    TU::StepPassed();
    return true;
}

bool StepGranted() {
    TU::StepIs("granted");
    if (!Typed("mv user " + g_guest + " permission set multivoid.lightning true")) return false;
    const int hostBefore = Struck();
    const uint32_t runs = RunsEnded();
    int struck = 0, made = 0;
    std::string reply;
    if (!GuestOrders(struck, reply)) return false;
    if (reply.rfind("Striking ", 0) != 0) return TU::Fail("the granted guest was answered '%hs'", reply.c_str()), false;
    if (struck != 1 || Struck() - hostBefore != 1)
        return TU::Fail("one order made %d strikes for the guest and %d for the host", struck, Struck() - hostBefore), false;
    if (!RunEnds(runs, made)) return false;
    TU::StepPassed();
    return true;
}

// A run of ten: a second order while it stands is turned down, and the cheats going off end it.
bool StepCut() {
    TU::StepIs("cut");
    const uint32_t runs = RunsEnded();
    std::string first, second;
    int made = 0;
    if (!Typed("lightning " + g_guest + " 10", first)) return false;
    if (first.rfind("Striking ", 0) != 0) return TU::Fail("the order was answered '%hs'", first.c_str()), false;
    if (!Typed("lightning " + g_guest, second)) return false;
    if (second.find(" is already being struck.") == std::string::npos)
        return TU::Fail("a second order was answered '%hs'", second.c_str()), false;
    if (!Cheats(false) || !RunEnds(runs, made)) return false;
    if (made >= 10) return TU::Fail("the run made all its strikes after the cheats went off"), false;
    TU::StepPassed();
    return true;
}

// The cheats are off since the step before.
bool StepOff() {
    TU::StepIs("off");
    int guestBefore = 0, guestNow = 0;
    if (!GuestStruck(guestBefore)) return false;
    const int hostBefore = Struck();
    std::string reply;
    if (!Typed("lightning " + g_guest, reply)) return false;
    if (reply != "Cheats are off in this game.")
        return TU::Fail("with cheats off the order was answered '%hs'", reply.c_str()), false;
    if (!GuestStruck(guestNow)) return false;
    if (Struck() != hostBefore || guestNow != guestBefore) return TU::Fail("with cheats off a strike was made"), false;
    TU::StepPassed();
    return true;
}

// Called after host_notice's own subscriber, which was added first, so the count it reads includes this birth.
void OnBirth(uint8_t slot, coop::prop_drop_intent::BirthSource source, const std::wstring&, const std::wstring& cls,
             void*) {
    if (slot != kGuest || source != coop::prop_drop_intent::BirthSource::DropIntent || cls != kNestClass) return;
    const int n = ++g_nests;
    const int told = static_cast<int>(HN::dev::Told() - g_toldBase);
    if (n < kNests && told) g_toldEarly = true;
    if (n == kNests) g_toldAtLast = told;
}

bool StepNests() {
    TU::StepIs("nests");
    bool watched = false;
    TU::OnGT([&] {
        g_toldBase = HN::dev::Told();
        watched = ue_wrap::asset_load::LoadObjectByPath(kNestPath) &&
                  coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirth);
    });
    if (!watched) return TU::Invalid("the nests' births cannot be watched"), false;
    const auto early = [] {
        if (g_toldEarly) TU::Fail("the host was told before the twentieth nest");
    };
    const int sent = TU::Send("nests");
    std::string text;
    if (TU::Await(sent, kLayS, text, [] { return false; }, early) != TU::Answer::Ok) return false;
    if (!TU::Poll("the twentieth nest on the host", kAnswerS, [] { return g_nests >= kNests; }))
        return TU::Invalid("the host accepted %d of the guest's nests", g_nests.load()), false;
    if (g_toldEarly) return early(), false;
    if (g_toldAtLast != 1) return TU::Fail("at the twentieth nest the host was told %d time(s)", g_toldAtLast.load()), false;
    TU::StepPassed();
    return true;
}

void PutBack(bool cheatsWere) {
    TU::OnGT([&] {
        coop::command_sync::Submit("mv user " + g_guest + " permission unset multivoid.lightning");
        coop::command_sync::Submit("mv user " + g_guest + " permission unset multivoid.dev.local.cheats");
        coop::command_sync::Submit(cheatsWere ? "set net.cheats yes" : "set net.cheats no");
        Guard(false);
    });
}

void Lead() {
    if (!PS::Begin(TU::Tag()) || !DS::HostUp() || !DS::GuestAlive()) return;
    if (!Watch()) return TU::Invalid("the host's strikes and replies cannot be watched");
    bool cheatsWere = false;
    if (Stage(cheatsWere) && StepStrikes() && StepRight() && StepGranted() && StepCut() && StepOff() && StepNests() &&
        TU::Asked("done", kAnswerS))
        TU::PassAll();
    if (!g_guest.empty()) PutBack(cheatsWere);
}

}  // namespace

DWORD WINAPI Thread(LPVOID) {
    TU::Open("lightning", "lgtn");
    if (!harness::autotest::IsClientRole()) Lead();
    else if (Watch()) TU::RunGuest(&DS::GuestReady, "", [] {}, &GuestRun);
    else UE_LOGE("lightning: the guest's strikes and replies cannot be watched -- it does not answer");
    return 0;
}

}  // namespace coop::dev::lightning_drill
