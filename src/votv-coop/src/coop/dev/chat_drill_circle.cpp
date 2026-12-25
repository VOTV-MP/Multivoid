// coop/dev/chat_drill_circle.cpp -- see coop/dev/chat_drill_circle.h.

#include "coop/dev/chat_drill_circle.h"

#include "coop/comms/chat_channels.h"
#include "coop/comms/chat_circle.h"
#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_log.h"
#include "coop/comms/chat_sync.h"
#include "coop/comms/chat_table.h"
#include "coop/comms/chat_words.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/command_drill.h"
#include "coop/dev/director/director.h"
#include "coop/dev/drill_chat_pace.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/shelter_spot.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "harness/autotest/peer_signal.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile_names.h"
#include "ue_wrap/engine/engine.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace coop::dev::chat_drill_circle {
namespace {

namespace CF = coop::chat_feed;
namespace CS = coop::chat_sync;
namespace CT = coop::chat_table;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;

// The drill's lines, by index; kStep is the step a line belongs to, which a verdict names instead of its text.
enum LineId : int { kHostAlone, kC1Near, kC2Far, kC1All, kC1Old, kLineCount };
constexpr const char* kText[kLineCount] = {
    "[chat-drill] host circle 0",
    "[chat-drill] c1 circle 1",
    "[chat-drill] c2 circle 2",
    "[chat-drill] c1 circle 3",
    "[chat-drill] c1 circle 5",
};
constexpr int kStep[kLineCount] = {0, 1, 2, 3, 5};

constexpr uint16_t kNearbyMetres = 15;
constexpr uint16_t kMovedMetres = 20;       // step 5's change of who hears
constexpr float    kBesideCm = 1000.f;      // client 1 stands at most this far from the host
constexpr float    kAwayCm = 4000.f;        // client 2 stands further than this
constexpr uint64_t kPollMs = 100;
constexpr uint64_t kArrivedMs = 5000;       // both clients say they stand: the poses that show it are here by then
constexpr unsigned kPeerWaitS = 300;        // a wait that includes another peer's boot or walk
constexpr unsigned kStepWaitS = 90;         // every other wait
constexpr int      kWalkDeadlineS = 180;

enum class Phase : uint8_t {
    Ready,
    HOwn0, HGuests, HStep1, HStep2, HStep3, HBack, HStep5,   // the host
    C1Find, C1Walk, C1Go1, C1Own1, C1Go3, C1Own3, C1New, C1Gone,     // client 1
    C2Find, C2Walk, C2Go2, C2Own2, C2All,                            // client 2, first life
    C2Seed, C2Last,                                          // client 2, second life
    Done,
};

Phase g_phase = Phase::Ready;
int g_slot = 0;
const char* g_role = "";
const char* g_what = "";
uint64_t g_phaseStartMs = 0;
unsigned g_budgetS = 0;
uint64_t g_lastPollMs = 0;
uint64_t g_arrivedMs = 0;     // host: since when both clients say they stand where they should
uint64_t g_lastSaidMs = 0;
uint32_t g_allowed = 0;       // the lines this peer's life may get, a bit per LineId
bool g_secondLife = false;    // client 2 after its rejoin: its seed is judged, not the live lines alone
bool g_nobodyExpected = false;
bool g_goneExpected = false;
uint32_t g_commits = 0;       // host: chat_sync's count before the step's line
bool g_maskLogged = false;    // host: step 1's mask is said, under chat_circle_off
uint16_t g_nearbyId = 0;
uint16_t g_everyoneId = 0;
std::shared_ptr<coop::director::BackgroundWalk> g_walk;

// What one scan of the feed says, kept across scans: a line retires from the live tier and stays seen.
uint32_t g_seen = 0;          // the lines got, a bit per LineId (live ones only, save in client 2's second life)
int g_retainedNow = 0;        // the drill's lines in the retained tier at the last scan
bool g_nobodySeen = false;
bool g_goneSeen = false;
int g_misNumbered = -1;       // a line applied with the wrong sort of number

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void Enter(Phase p, unsigned budgetS, const char* what) {
    g_phase = p;
    g_phaseStartMs = NowMs();
    g_budgetS = budgetS;
    g_what = what;
}

void End() {
    if (g_walk) coop::director::CancelBackgroundWalk(*g_walk);
    g_walk.reset();
    g_phase = Phase::Done;
}

void Pass(const char* detail) {
    UE_LOGI("[CHAT-DRILL] %s PASS", g_role);
    RV::Say("chat-circle", RV::Outcome::Pass, "%s", detail);
    ue_wrap::log::Flush();
    End();
}

void Fail(const char* why) {
    UE_LOGW("[CHAT-DRILL] %s FAIL: %s", g_role, why);
    RV::Say("chat-circle", RV::Outcome::Fail, "%s", why);
    ue_wrap::log::Flush();
    End();
}

void Abort(const char* why) {
    UE_LOGW("[CHAT-DRILL] %s ABORT: INVALID, %s", g_role, why);
    RV::Say("chat-circle", RV::Outcome::Invalid, "%s", why);
    ue_wrap::log::Flush();
    End();
}

// A time bound says INVALID only: the drill could not measure, which is neither green nor red.
bool BudgetOut() {
    if (NowMs() - g_phaseStartMs < static_cast<uint64_t>(g_budgetS) * 1000) return false;
    char why[160];
    std::snprintf(why, sizeof(why), "%s not reached in %u s", g_what, g_budgetS);
    Abort(why);
    return true;
}

bool Signalled(const char* name) {
    std::string unused;
    return PS::Peek(name, unused);
}

void Say(LineId line, uint16_t channelId) {
    CS::QueueSend(channelId, kText[line]);
    g_lastSaidMs = NowMs();
}

// A client's next line is not said before the host's chat rate admits it (coop/dev/drill_chat_pace.h).
bool MaySay() { return NowMs() - g_lastSaidMs >= coop::dev::kTalkEveryMs; }

bool Seen(LineId line) { return (g_seen & (1u << line)) != 0; }

void Scan() {
    const std::string nobody = coop::chat_words::AnswerText(coop::net::ChatAnswerReason::NobodyNear, kNearbyMetres);
    const std::string gone = coop::chat_words::AnswerText(coop::net::ChatAnswerReason::ChannelGone, 0);
    g_retainedNow = 0;
    const std::function<void(const CF::RowView&)> fn = [&](const CF::RowView& r) {
        if (r.line == nobody) { g_nobodySeen = true; return; }
        if (r.line == gone) { g_goneSeen = true; return; }
        for (int i = 0; i < kLineCount; ++i) {
            if (r.line != kText[i]) continue;
            if (r.retained) ++g_retainedNow;
            // A numbered line's key holds its number above; an unnumbered one a local count below.
            const bool numbered = (r.key & 0xFFFFFFFFu) == 0;
            // A line a client is seeded with is judged in client 2's second life alone, step 4.
            if (r.retained && !g_secondLife && !(g_allowed & (1u << i))) return;
            g_seen |= 1u << i;
            if (numbered != (i == kC1All) && (g_allowed & (1u << i))) g_misNumbered = i;
            return;
        }
    };
    CF::ForEachRow(fn);
}

// The rules that hold at every phase. False when one is broken and said.
bool Judge() {
    char why[96];
    for (int i = 0; i < kLineCount; ++i) {
        if ((g_seen & (1u << i)) && !(g_allowed & (1u << i))) {
            std::snprintf(why, sizeof(why), "got the line of step %d, which it must not", kStep[i]);
            Fail(why);
            return false;
        }
    }
    if (g_misNumbered >= 0) {
        std::snprintf(why, sizeof(why), "the line of step %d was applied %s a number", kStep[g_misNumbered],
                      g_misNumbered == kC1All ? "without" : "with");
        Fail(why);
        return false;
    }
    if (g_nobodySeen && !g_nobodyExpected) { Fail("was told nobody is near, which it must not be"); return false; }
    if (g_goneSeen && !g_goneExpected) { Fail("was told the chat changed, which it must not be"); return false; }
    return true;
}

// Host: once a line is committed after the step's mark, its speaker and receivers are judged. False while none has
// been, or when it was wrong and said.
bool CommittedTo(int speaker, uint32_t mask, int step) {
    const CS::Committed c = CS::LastCommitted();
    if (c.count == g_commits) return false;
    if (c.count == g_commits + 1 && c.slot == speaker && c.reached == mask) return true;
    char why[128];
    std::snprintf(why, sizeof(why), "step %d: %u line(s) committed, the last from slot %u to 0x%x, want slot %d to 0x%x",
                  step, c.count - g_commits, static_cast<unsigned>(c.slot), c.reached, speaker, mask);
    Fail(why);
    return false;
}

// The first red: every seated player hears a nearby line.
bool CircleOff() {
    static const bool v = coop::config::ResolveFlag(::coop::config_registry::rows::chat_circle_off);
    return v;
}

// Host, step 1: true once its line is committed, to the right slots. Under chat_circle_off they are logged and not
// judged, so the red ends on client 2's own check of the line it got.
bool Step1Committed() {
    if (!CircleOff()) return CommittedTo(1, 0x3u, 1);
    const CS::Committed c = CS::LastCommitted();
    if (c.count == g_commits) return false;
    if (!g_maskLogged) {
        UE_LOGI("[CHAT-DRILL] host step 1 went to 0x%x, not judged with chat_circle_off", c.reached);
        g_maskLogged = true;
    }
    return true;
}

void Mark(Phase next, unsigned budgetS, const char* what, const char* signal) {
    g_commits = CS::LastCommitted().count;
    PS::Mark(signal);
    Enter(next, budgetS, what);
}

// The host's table, published and sent.
bool Publish(coop::chat_channels::Table table) {
    if (!CT::SetHost(std::move(table))) {
        Abort("the host's channel table was refused");
        return false;
    }
    CS::BroadcastTable();
    return true;
}

void StartHost(coop::net::Session* session) {
    if (session->IsSlotConnected(1) || session->IsSlotConnected(2)) {
        Abort("a client was connected before the host was alone for step 0");
        return;
    }
    using coop::chat_channels::Word;
    coop::chat_channels::Table table;
    table.rows.push_back({.word = Word::Nearby, .metres = kNearbyMetres, .overhead = true});
    table.rows.push_back({.word = Word::Everyone, .sign = '!', .overhead = true});
    if (!Publish(std::move(table))) return;
    const auto live = CT::Current();
    g_nearbyId = live->rows[0].id;
    g_everyoneId = live->rows[1].id;
    g_allowed = (1u << kHostAlone) | (1u << kC1Near) | (1u << kC1All);
    g_commits = CS::LastCommitted().count;
    Say(kHostAlone, g_nearbyId);
    Enter(Phase::HOwn0, kStepWaitS, "the host's line of step 0");
}

// Client 1 beside the host and client 2 far, as the host's own reading of places has it.
void WaitForPlaces(coop::net::Session* session) {
    float one = -1.f, two = -1.f;
    if (session->IsSlotWorldReady(1) && session->IsSlotWorldReady(2) && Signalled("circle-c1-near") &&
        Signalled("circle-c2-away")) {
        if (g_arrivedMs == 0) g_arrivedMs = NowMs();
        coop::chat_circle::Around around;
        coop::chat_circle::Gather(0x7u, &around);
        const auto apart = [&around](int slot) {
            const coop::chat_circle::Place& a = around.places[0];
            const coop::chat_circle::Place& b = around.places[slot];
            if (!a.known || !b.known) return -1.f;
            return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z));
        };
        one = apart(1);
        two = apart(2);
        if (one >= 0.f && one <= kBesideCm && two > kAwayCm) {
            UE_LOGI("[CHAT-DRILL] host places: c1 %.0f m, c2 %.0f m", one / 100.f, two / 100.f);
            Mark(Phase::HStep1, kStepWaitS, "client 1's line of step 1", "circle-go1");
            return;
        }
        // Both say they have arrived: two places that are known and still wrong will not become right by waiting.
        if (one >= 0.f && two >= 0.f && NowMs() - g_arrivedMs >= kArrivedMs) {
            char why[96];
            std::snprintf(why, sizeof(why), "the clients arrived %.0f m and %.0f m from the host", one / 100.f, two / 100.f);
            Abort(why);
            return;
        }
    }
    if (NowMs() - g_phaseStartMs >= static_cast<uint64_t>(g_budgetS) * 1000) {
        char why[128];
        std::snprintf(why, sizeof(why), "client 1 beside the host and client 2 away not seen in %u s (%.0f cm, %.0f cm)",
                      g_budgetS, one, two);
        Abort(why);
    }
}

// The record's lines a joiner would be seeded with now.
int SeedCount() {
    const auto table = CT::Current();
    int n = 0;
    coop::chat_log::ForEach([&](const coop::chat_log::Row& row) {
        if (CT::Find(*table, row.channel)) ++n;
    });
    return n;
}

void StepHost(coop::net::Session* session) {
    switch (g_phase) {
    case Phase::HOwn0:
        if (Seen(kHostAlone) && CommittedTo(0, 0x1u, 0)) Enter(Phase::HGuests, kPeerWaitS, "the clients' places");
        break;
    case Phase::HGuests:
        WaitForPlaces(session);
        return;
    case Phase::HStep1:
        if (Step1Committed() && Seen(kC1Near) && Signalled("circle-c1-1"))
            Mark(Phase::HStep2, kStepWaitS, "client 2's line of step 2", "circle-go2");
        break;
    case Phase::HStep2:
        if (CommittedTo(2, 0x4u, 2) && Signalled("circle-c2-2"))
            Mark(Phase::HStep3, kStepWaitS, "client 1's line of step 3 at every peer", "circle-go3");
        break;
    case Phase::HStep3:
        if (CommittedTo(1, 0x7u, 3) && Seen(kC1All) && Signalled("circle-c1-3") && Signalled("circle-c2-3")) {
            PS::Mark("circle-seed", std::to_string(SeedCount()));
            Enter(Phase::HBack, kPeerWaitS, "client 2 back and its history judged");
        }
        break;
    case Phase::HBack:
        if (Signalled("circle-c2-4")) {
            coop::chat_channels::Table table = *CT::Current();
            table.rows[0].metres = kMovedMetres;
            if (!Publish(std::move(table))) return;
            const auto live = CT::Current();
            if (live->rows[0].id == g_nearbyId || live->rows[1].id != g_everyoneId) {
                Fail("step 5: a change of who hears did not give that channel alone a new id");
                return;
            }
            Mark(Phase::HStep5, kStepWaitS, "client 1's line to the old channel answered", "circle-new");
        }
        break;
    case Phase::HStep5:
        if (Signalled("circle-c1-5")) {
            if (CS::LastCommitted().count != g_commits) {
                Fail("step 5: a line to a channel that is gone was committed");
                return;
            }
            Pass("every line went to who hears it and the record holds the line everyone heard");
            return;
        }
        break;
    default:
        return;
    }
    if (g_phase != Phase::Done) BudgetOut();
}

// Starts a director walk for this client; `next` judges its end.
void Walk(const ue_wrap::FVector& to, float reachCm, Phase next, const char* what) {
    g_walk = coop::director::StartBackgroundWalk(to, reachCm, kWalkDeadlineS);
    Enter(next, kPeerWaitS, what);
}

// Client 1 walks to the host, where the host's puppet stands on this screen.
void StartC1() {
    coop::RemotePlayer* host = coop::players::Registry::Get().Puppet(0);
    ue_wrap::FVector at{};
    if (!host || !host->valid() || !host->TryGetStreamedLocation(at)) return;
    g_allowed = (1u << kC1Near) | (1u << kC1All);
    Walk(at, 500.f, Phase::C1Walk, "the walk to the host");
}

// Client 2 goes to whichever of the base's bed spot and the KPP gate is the farther from the HOST: both are spots the
// game accepts, and the director places a walker at the one near its goal when the walk would cross the map.
void StartC2() {
    void* pawn = coop::players::Registry::Get().Local();
    coop::RemotePlayer* host = coop::players::Registry::Get().Puppet(0);
    ue_wrap::FVector at{};
    if (!pawn || !host || !host->valid() || !host->TryGetStreamedLocation(at)) return;
    namespace PN = ue_wrap::profile::name;
    const coop::shelter_spot::Target bed = coop::shelter_spot::Choose(pawn);
    const ue_wrap::FVector kpp{PN::kKPPSpawnX, PN::kKPPSpawnY, PN::kKPPSpawnZ};
    const ue_wrap::FVector spot{bed.x, bed.y, bed.z};
    const auto sq = [&at](const ue_wrap::FVector& p) {
        return (p.X - at.X) * (p.X - at.X) + (p.Y - at.Y) * (p.Y - at.Y);
    };
    const bool useBed = bed.kind == coop::shelter_spot::Kind::Bed && sq(spot) > sq(kpp);
    g_allowed = (1u << kC2Far) | (1u << kC1All);
    Walk(useBed ? spot : kpp, 300.f, Phase::C2Walk, "the walk away from the host");
}

// True once the walk reached its goal; a failed one ends the drill as INVALID.
bool Walked() {
    if (!g_walk) return false;
    const int state = g_walk->state.load();
    if (state == 0) return false;
    g_walk.reset();
    if (state == 1) return true;
    Abort("the director's walk did not reach its goal");
    return false;
}

// This client holds the host's two-channel table.
bool HaveTable() {
    if (!CT::FromHost()) return false;
    const auto live = CT::Current();
    if (live->rows.size() != 2) return false;
    if (g_nearbyId == 0) {
        g_nearbyId = live->rows[0].id;  // step 5 writes to this id after the host has replaced it
        g_everyoneId = live->rows[1].id;
    }
    return true;
}

void StepClient() {
    switch (g_phase) {
    case Phase::C1Find:
        StartC1();
        break;
    case Phase::C2Find:
        StartC2();
        break;
    case Phase::C1Walk:
        if (Walked()) {
            PS::Mark("circle-c1-near");
            Enter(Phase::C1Go1, kPeerWaitS, "the host's go for step 1");
        }
        break;
    case Phase::C1Go1:
        if (Signalled("circle-go1") && HaveTable()) {
            Say(kC1Near, g_nearbyId);
            Enter(Phase::C1Own1, kStepWaitS, "this client's line of step 1");
        }
        break;
    case Phase::C1Own1:
        if (Seen(kC1Near)) {
            PS::Mark("circle-c1-1");
            Enter(Phase::C1Go3, kStepWaitS, "the host's go for step 3");
        }
        break;
    case Phase::C1Go3:
        if (Signalled("circle-go3") && MaySay()) {
            Say(kC1All, g_everyoneId);
            Enter(Phase::C1Own3, kStepWaitS, "this client's line of step 3");
        }
        break;
    case Phase::C1Own3:
        if (Seen(kC1All)) {
            PS::Mark("circle-c1-3");
            Enter(Phase::C1New, kPeerWaitS, "the host's changed table");
        }
        break;
    case Phase::C1New:
        if (Signalled("circle-new") && MaySay()) {
            g_goneExpected = true;
            Say(kC1Old, g_nearbyId);
            Enter(Phase::C1Gone, kStepWaitS, "the answer that the chat changed");
        }
        break;
    case Phase::C1Gone:
        if (g_goneSeen) {
            PS::Mark("circle-c1-5");
            Pass("got its own lines and Everyone's, and was told the chat changed");
            return;
        }
        break;
    case Phase::C2Walk:
        if (Walked()) {
            PS::Mark("circle-c2-away");
            Enter(Phase::C2Go2, kPeerWaitS, "the host's go for step 2");
        }
        break;
    case Phase::C2Go2:
        if (Signalled("circle-go2") && HaveTable()) {
            g_nobodyExpected = true;
            Say(kC2Far, g_nearbyId);
            Enter(Phase::C2Own2, kStepWaitS, "this client's line of step 2 and the answer to it");
        }
        break;
    case Phase::C2Own2:
        if (Seen(kC2Far) && g_nobodySeen) {
            PS::Mark("circle-c2-2");
            Enter(Phase::C2All, kStepWaitS, "client 1's line of step 3");
        }
        break;
    case Phase::C2All:
        // Step 3's line travels behind step 1's on one lane: with it here, step 1's never came.
        if (Seen(kC1All)) {
            PS::Mark("circle-c2-3");
            UE_LOGI("[CHAT-DRILL] c2 LIFE1 DONE");
            ue_wrap::log::Flush();
            End();
            return;
        }
        break;
    case Phase::C2Seed: {
        std::string text;
        if (!CT::FromHost() || !PS::Peek("circle-seed", text)) break;
        const int held = std::atoi(text.c_str());
        if (g_retainedNow < held) break;
        if (!Seen(kC1All)) {
            Fail("step 4: the history lacks the line of step 3");
            return;
        }
        PS::Mark("circle-c2-4");
        Enter(Phase::C2Last, kStepWaitS, "the end of step 5");
        break;
    }
    case Phase::C2Last:
        if (Signalled("circle-c1-5")) {
            Pass("the history holds the line everyone heard and no nearby one");
            return;
        }
        break;
    default:
        return;
    }
    if (g_phase != Phase::Done) BudgetOut();
}

void Start(coop::net::Session* session) {
    const bool host = session->role() == coop::net::Role::Host;
    if (host ? !coop::host_world_settle::Settled() : !coop::dev::command_drill::ClientReady(session)) return;
    g_slot = host ? 0 : static_cast<int>(coop::players::Registry::Get().LocalPeerId());
    static char role[8];
    std::snprintf(role, sizeof(role), "c%d", g_slot);
    g_role = host ? "host" : role;
    if (g_slot > 2) {
        UE_LOGI("[CHAT-DRILL] %s circle: no part for this client", g_role);
        g_phase = Phase::Done;
        return;
    }
    if (!PS::Begin("chat-circle")) {
        Abort("VOTVCOOP_CAN_DIR is unset");
        return;
    }
    if (host) {
        StartHost(session);
    } else if (g_slot == 1) {
        Enter(Phase::C1Find, kStepWaitS, "the host's copy on this screen");
    } else if (Signalled("circle-c2-3")) {
        // Only a first life of this run leaves that signal, so this is the second.
        g_secondLife = true;
        g_allowed = 1u << kC1All;
        Enter(Phase::C2Seed, kStepWaitS, "the table and the seeded history");
    } else {
        Enter(Phase::C2Find, kStepWaitS, "this client's own place");
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (g_phase == Phase::Done) return;
    const uint64_t now = NowMs();
    if (now - g_lastPollMs < kPollMs) return;
    g_lastPollMs = now;
    if (g_phase == Phase::Ready) {
        Start(session);
        return;
    }
    Scan();
    if (!Judge()) return;
    if (g_slot == 0) StepHost(session);
    else StepClient();
}

void OnDisconnect() {
    End();
    g_phase = Phase::Ready;
    g_lastPollMs = 0;
    g_arrivedMs = 0;
    g_lastSaidMs = 0;
    g_allowed = 0;
    g_seen = 0;
    g_retainedNow = 0;
    g_secondLife = false;
    g_nobodyExpected = false;
    g_goneExpected = false;
    g_nobodySeen = false;
    g_goneSeen = false;
    g_misNumbered = -1;
    g_maskLogged = false;
    g_nearbyId = 0;
    g_everyoneId = 0;
}

}  // namespace coop::dev::chat_drill_circle
