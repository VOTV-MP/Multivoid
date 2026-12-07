// coop/dev/seams_drill_finale.cpp -- the seams phase's last leg: the client leaves and rejoins (mp.py --rejoin), and the host
// judges the departure (a double or a wrong GUID when announced, an absence at the rejoined client's first line). See
// coop/dev/seams_drill.h.
//
//   HOST   -- reads the GUID the roster holds for the client's slot, says the finale is ready, and waits for the rejoined
//             client's line; there the slot's departure must have been announced once, with that GUID (the client's, not an
//             empty or a successor's). It then waits for a profile of the rejoined client to arrive, and says PASS.
//   c1     -- life 1 waits for the host's finale line, prints the rig's rejoin marker and idles until the rig ends it.
//             Life 2 (VOTVCOOP_SEAMS_DRILL_REJOIN=1) says its first line once its join is over.
// Every wait is on the other peer's line or a counter's rise; a bound only says INVALID.

#include "coop/dev/prop_act_drill.h"
#include "coop/dev/seams_drill.h"

#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/player_handshake.h"

#include "ue_wrap/core/log.h"

#include <cstdint>
#include <string>

namespace coop::dev::prop_act_drill::detail {
namespace {

namespace SD = coop::dev::seams_drill;

constexpr uint64_t kRejoinBoundMs = 600000;   // HOST: the finale line to the rejoined client's line (a relaunch and a join)
constexpr uint64_t kArrivalBoundMs = 120000;  // HOST: that line to the rejoined client's profile

std::string FinaleHead() { return std::string(kTag) + " host seams finale ready"; }
std::string RejoinedHead() { return std::string(kTag) + " c" + std::to_string(kClientSlot) + " rejoined done "; }

enum class HStage : uint8_t { Start, AwaitRejoined, AwaitProfile };
HStage g_stage = HStage::Start;
uint64_t g_stageMs = 0;
std::string g_guid;               // the GUID the roster held for the client before it left
bool g_sawDeparture = false;
uint32_t g_arrivedAtDeparture = 0;

bool g_markerPrinted = false;     // c1 life 1
bool g_secondSaid = false;        // c1 life 2
uint64_t g_nextPollMs = 0;

void Enter(HStage s) {
    g_stage = s;
    g_stageMs = NowMs();
}

bool Expired(uint64_t bound) { return NowMs() - g_stageMs > bound; }

bool Fail(const std::string& why) {
    HostVerdict(End::Fail, "seams", "finale: ", why);
    return true;
}

bool Invalid(const std::string& why) {
    HostVerdict(End::Invalid, "seams", "finale: ", why);
    return true;
}

// What is wrong with the departures announced so far, empty while they hold. A second departure, another slot or another GUID
// is known the moment it is announced; only an absence waits for the rejoined client's line.
std::string DepartureFault(const SD::Counts& c) {
    if (c.departed > 1) return std::to_string(c.departed) + " departures were announced, 1 expected";
    if (c.departed == 1 && (c.lastDepartedSlot != kClientSlot || c.lastDepartedGuid != g_guid))
        return "the departure was announced for slot " + std::to_string(c.lastDepartedSlot) + " with GUID '" +
               c.lastDepartedGuid + "', not the client's '" + g_guid + "'";
    return {};
}

bool HostFinale() {
    SD::Counts& c = SD::Get();
    const uint64_t now = NowMs();
    if (now < g_nextPollMs) return false;
    g_nextPollMs = now + kPollEveryMs;
    if (c.faults) return Fail("an announce broke its own contract: " + c.firstFault);
    switch (g_stage) {
    case HStage::Start:
        g_guid = coop::player_handshake::GuidForSlot(kClientSlot);
        if (g_guid.empty()) return Fail("the host holds no GUID for the client's slot before it leaves");
        Say(FinaleHead());
        UE_LOGI("%s host seams: the finale is ready; the client's GUID is read before it leaves", kTag);
        Enter(HStage::AwaitRejoined);
        return false;
    case HStage::AwaitRejoined: {
        // The departure is seen as it happens, so the profiles that follow it can be told from the ones before.
        if (!g_sawDeparture && c.departed >= 1) {
            g_sawDeparture = true;
            g_arrivedAtDeparture = c.arrived;
        }
        const std::string wrong = DepartureFault(c);
        if (!wrong.empty()) return Fail(wrong);
        if (!ClientSaid(kClientSlot, RejoinedHead(), nullptr)) {
            if (Expired(kRejoinBoundMs)) return Invalid("the rejoined client never said its first line");
            return false;
        }
        // The line decides only an absence: the departure came before the client could rejoin.
        if (c.departed == 0) return Fail("0 departures were announced, 1 expected");
        UE_LOGI("%s host seams: the departure was announced once, with the client's GUID", kTag);
        Enter(HStage::AwaitProfile);
        return false;
    }
    case HStage::AwaitProfile:
        if (c.arrived <= g_arrivedAtDeparture) {
            if (Expired(kArrivalBoundMs)) return Invalid("no profile of the rejoined client arrived");
            return false;
        }
        if (c.lastArrivalSlot != kClientSlot || c.lastArrivalGuid != g_guid)
            return Fail("the profile that arrived after the rejoin is not the client's");
        HostEnds(End::Pass, "the five signals held, the departure with the client's GUID");
        UE_LOGI("%s host seams PASS -- every signal counted exactly once per occurrence", kTag);
        return true;
    }
    return false;
}

// Called at the core's poll (the client machine gates it), from the first step on.
bool ClientFinale() {
    if (g_markerPrinted) return false;
    if (!HostSaid(FinaleHead(), nullptr)) return false;
    // The rows are judged; the rig ends this life on the marker and starts the next one.
    g_markerPrinted = true;
    UE_LOGI("%s CLIENT LIFE DONE", kTag);
    return false;
}

}  // namespace

bool SeamsFinale(coop::net::Session*, bool host) { return host ? HostFinale() : ClientFinale(); }

// The rejoined client: its first line, once its join is over.
void SeamsRejoinedTick(coop::net::Session* s) {
    if (g_secondSaid || !s) return;
    void* const player = coop::players::Registry::Get().Local();
    if (!player || !OwnJoinOver() || !s->connected() || coop::players::Registry::Get().LocalPeerId() != kClientSlot) return;
    Say(RejoinedHead() + "ok");
    g_secondSaid = true;
    UE_LOGI("%s c%d second life said its first line", kTag, kClientSlot);
}

void SeamsFinaleReset() {
    g_stage = HStage::Start;
    g_stageMs = g_nextPollMs = 0;
    g_guid.clear();
    g_sawDeparture = false;
    g_arrivedAtDeparture = 0;
    g_markerPrinted = false;
    g_secondSaid = false;
}

}  // namespace coop::dev::prop_act_drill::detail
