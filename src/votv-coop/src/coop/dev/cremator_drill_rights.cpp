// coop/dev/cremator_drill_rights.cpp -- the cremate-rights arms of the cremator drill: a /cremate trip whose caller has
// lost the right by the time it acts. The host starts the trips itself (coop/moderation/cremate, with a reply function
// of its own) and judges them from the one end line each says; the client only stands. See coop/dev/cremator_drill.h.
//
// The first trip's caller is a seat nobody holds, which is what a kicked helper leaves behind, asked through the command
// layer's own check: the client must land, be let go, and the machine must not be started. The second trip's check says
// yes until the client's burning is seen and no after: the client must die by the fire and keep its seat.

#include "cremator_drill_rights.h"  // co-located private header (src tree, not include/)
#include "cremator_dev_support.h"
#include "cremator_drill_g2.h"      // the drill's bounds, its verdict line and its waits

#include "harness/autotest.h"  // IsClientRole
#include "harness/autotest/peer_signal.h"
#include "harness/session_runtime.h"

#include "coop/commands/command_sync.h"  // CremateStillMay, the check a /cremate order carries
#include "coop/interactables/cremator_occupancy.h"
#include "coop/interactables/cremator_state.h"  // the host's run edge: the lever was pulled
#include "coop/moderation/cremate.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/puppet_events.h"  // the client's burning, off its pose stream
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/cremator.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <string_view>

namespace coop::dev::cremator_drill {
namespace {

namespace C  = ue_wrap::cremator;
namespace CR = coop::moderation::cremate;
namespace CS = coop::dev::cremator_support;
namespace PS = harness::autotest::peer_signal;
using namespace detail;
using PS::Await;
using PS::Mark;

constexpr uint8_t kClientSlot = 1;
constexpr int kTripSec = 240;  // a trip's end line: past it the drill could not measure
constexpr CR::ReplySeat kNobody{2, 1};  // no session of two holds slot 2

constexpr const char* kLetGo = " was let go: the player who sent them may no longer do that.";
constexpr const char* kStays =
    " was cremated and stays in the game: the player who sent them may no longer do that.";

std::mutex  g_lineMu;
std::string g_endLine;  // the first line the running trip said: a trip says nothing before its end

std::atomic<bool> g_ran{false};       // the host's cremator run came on
std::atomic<bool> g_burnSeen{false};  // a pose of the client arrived with the burning bit
std::atomic<int>  g_yes{0}, g_no{0};  // what the second trip's check answered

void OnLine(const CR::ReplySeat& to, std::string_view line) {
    UE_LOGI("cremator-drill: HOST trip line to slot %d: '%hs'", to.slot, ue_wrap::log::Text(line).c_str());
    std::lock_guard<std::mutex> lk(g_lineMu);
    if (g_endLine.empty()) g_endLine = std::string(line);
}

std::string EndLine() {
    std::lock_guard<std::mutex> lk(g_lineMu);
    return g_endLine;
}

void OnHostRun(void* /*cremator*/, bool active) {
    if (active) g_ran.store(true);
}

void OnPose(uint8_t slot, const coop::net::PoseSnapshot& pose) {
    if (slot == kClientSlot && (pose.stateBits & coop::net::kStateBitBurning) != 0) g_burnSeen.store(true);
}

CR::TripStands YesUntilBurn(const CR::ReplySeat&, std::string_view) {
    const bool may = !g_burnSeen.load();
    (may ? g_yes : g_no).fetch_add(1);
    UE_LOGI("cremator-drill: HOST the trip asked its caller's right -- answered %hs", may ? "yes" : "no");
    return may ? CR::TripStands::Yes : CR::TripStands::CallerMayNot;
}

// One trip as the drill started it: what it is judged against.
struct Trip {
    std::string           nick;
    uint32_t              generation = 0;  // the client's seat when the trip started
    ue_wrap::CachedObjRef cremator;
};

// Starts a trip on the client. Game thread. False after the INVALID line said why.
bool StartTrip(const CR::ReplySeat& caller, CR::TripStands (*stillMay)(const CR::ReplySeat&, std::string_view),
               Trip& trip) {
    coop::net::Session& s = harness::session_runtime::Session();
    coop::RemotePlayer* puppet = coop::players::Registry::Get().Puppet(kClientSlot);
    ue_wrap::FVector from{};
    C::FireboxMove move;
    if (!puppet || !puppet->TryGetLocation(from) || C::FindFireboxMove(from, move) != C::MoveResult::Found) {
        Abort("cremate-rights: no puppet location or no cremator with a firebox");
        return false;
    }
    trip.cremator.Set(move.actor);
    trip.generation = s.peerGenerationForSlot(kClientSlot);
    trip.nick = coop::text::ToUtf8(coop::roster_ledger::DisplayName(kClientSlot));
    CR::Order order;
    order.target = coop::moderation::TokenFor(kClientSlot, coop::roster_ledger::Get(kClientSlot).playerNo,
                                              trip.generation);
    order.targetNick = trip.nick;
    order.callerNick = "The drill";
    order.caller = caller;
    order.stillMay = stillMay;
    order.targetId = s.ProvedGuidForSlotWithToken(kClientSlot, trip.generation);
    {
        std::lock_guard<std::mutex> lk(g_lineMu);
        g_endLine.clear();
    }
    g_ran.store(false);
    const CR::Result result = CR::Start(order, &OnLine, nullptr);
    if (result != CR::Result::Started) {
        Abort("cremate-rights: the trip did not start (result %d)", static_cast<int>(result));
        return false;
    }
    return true;
}

// The client still holds the seat the trip started with: a kick clears the proved id at once. Game thread.
bool Seated(const Trip& trip) {
    coop::net::Session& s = harness::session_runtime::Session();
    return s.peerGenerationForSlot(kClientSlot) == trip.generation &&
           !s.ProvedGuidForSlotWithToken(kClientSlot, trip.generation).empty();
}

bool Alive() {
    return coop::players::Registry::Get().LifeOf(kClientSlot) == coop::players::PuppetLife::Alive;
}

// The caller's seat is empty when the client lands: let go, the lever untouched, the door left open. A run that comes
// on fails it at once, before the trip has ended. False when the drill could not measure or the trip failed.
bool LetGoTrip() {
    Trip trip;
    bool started = false;
    OnGameThread([&] { started = StartTrip(kNobody, &coop::command_sync::CremateStillMay, trip); });
    if (!started) return false;
    if (!PS::WaitFor("the let-go trip's end line or a run", kTripSec,
                     [] { return g_ran.load() || !EndLine().empty(); }))
        return false;
    const std::string end = EndLine();
    bool seated = false, alive = false, doorOpen = false, active = true, anim = true;
    OnGameThread([&] {
        seated = Seated(trip);
        alive = Alive();
        void* c = trip.cremator.Get();
        if (!c) return;
        C::ReadDoorOpened(c, doorOpen);
        C::ReadActive(c, active);
        C::ReadAnim(c, anim);
    });
    const bool pulled = g_ran.load() || active || anim;
    const bool ok = end == trip.nick + kLetGo && !pulled && seated && alive && doorOpen;
    char what[400];
    std::snprintf(what, sizeof(what),
                  "let-go trip: end line '%s' (let go wanted), lever pulled=%d (0 wanted), client seated=%d alive=%d "
                  "(1 wanted), door open=%d (1 wanted)",
                  end.c_str(), pulled ? 1 : 0, seated ? 1 : 0, alive ? 1 : 0, doorOpen ? 1 : 0);
    Verdict(ok, "cremate-rights", what);
    return ok;
}

// The check says yes at the landing and no once the client has burnt: dead by the fire, told so, not kicked.
void BurntTrip(const char* arm) {
    g_burnSeen.store(false);
    g_yes.store(0);
    g_no.store(0);
    Trip trip;
    bool started = false;
    OnGameThread([&] { started = StartTrip(kNobody, &YesUntilBurn, trip); });
    if (!started) return;
    if (!PS::WaitFor("the burnt trip's end line", kTripSec, [] { return !EndLine().empty(); })) return;
    const std::string end = EndLine();
    bool seated = false, alive = false;
    OnGameThread([&] {
        seated = Seated(trip);
        alive = Alive();
    });
    const int yes = g_yes.load(), no = g_no.load();
    char what[400];
    std::snprintf(what, sizeof(what),
                  "burnt trip: end line '%s' (cremated and stays wanted), the check answered yes %d and no %d time(s) "
                  "(1 or more each wanted), client seated=%d (1 wanted), alive=%d (reported, not judged)",
                  end.c_str(), yes, no, seated ? 1 : 0, alive ? 1 : 0);
    Verdict(end == trip.nick + kStays && yes >= 1 && no >= 1 && seated, arm, what);
}

void RunHost(bool burnOnly) {
    const char* arm = burnOnly ? "cremate-rights-burn" : "cremate-rights";
    if (!Await("client_ready", kJoinSec)) return;
    if (!PS::WaitFor("slot 1's join settled", kSignalSec, [] {
            bool ok = false;
            OnGameThread([&] { ok = CS::SlotSettled(harness::session_runtime::Session(), kClientSlot); });
            return ok;
        }))
        return;
    bool listening = false;
    OnGameThread([&] {
        listening = coop::puppet_events::AddPoseListener(&OnPose) &&
                    coop::cremator_state::AddHostRunListener(&OnHostRun);
    });
    if (!listening) { Abort("%s: the listeners did not register", arm); return; }
    // The verb refuses a trip whose landing cannot be seen.
    if (!PS::WaitFor("the burn volume's watch live", kSignalSec, [] { return coop::cremator_occupancy::WatchLive(); }))
        return;
    if (burnOnly || LetGoTrip()) BurntTrip(arm);
    Mark("rights_over");
    UE_LOGI("cremator-drill: %hs DONE fails=%d", burnOnly ? "CREMATE-RIGHTS-BURN" : "CREMATE-RIGHTS", Fails());
}

void RunClient() {
    if (!HostPuppetUp()) return;
    Mark("client_ready");
    if (!Await("rights_over", kSignalSec + 2 * kTripSec)) return;
    UE_LOGI("cremator-drill: DONE on client");
}

}  // namespace

void RunRights(bool burnOnly) {
    if (harness::autotest::IsClientRole()) RunClient();
    else RunHost(burnOnly);
}

}  // namespace coop::dev::cremator_drill
