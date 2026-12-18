// coop/dev/chat_drill_bubble.cpp -- see coop/dev/chat_drill_bubble.h.

#include "coop/dev/chat_drill_bubble.h"

#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_sync.h"
#include "coop/dev/command_drill.h"
#include "coop/net/session.h"
#include "coop/player/nameplate.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/chat/emoji_brush.h"
#include "ue_wrap/core/log.h"
#include "ui/nameplate_bubble.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <string_view>

namespace coop::dev::chat_drill_bubble {
namespace {

namespace CF = coop::chat_feed;
namespace RV = coop::rig_verdict;

// The host's two lines, and the one line client 1 says on the second. The cue is found by its head; the bubble
// line is a bubble's message, which the bubble shows without the speaker's name.
constexpr std::string_view kLoadLine = "[chat-drill] host load";
constexpr std::string_view kGoHead = "[chat-drill] host go";
constexpr std::string_view kBubbleLine = ":smile: :smile:spin [shake]rich bubble[/shake]";

constexpr int kPeerSlot = 1;
constexpr uint64_t kPollMs = 100;
constexpr unsigned kReadyWaitS = 180;  // the emoji table (the game's assets, then bounded retries) and a framed puppet
constexpr unsigned kSeenWaitS = 60;    // a frame that draws the bubble past its pop-in
constexpr unsigned kGoWaitS = 300;     // client 1's wait includes the host's wait for its plate

enum class Phase : uint8_t { Ready, HostWaitReady, HostWaitSeen, ClientWaitGo, Done };

Phase g_phase = Phase::Ready;
const char* g_role = "";
const char* g_what = "";
uint64_t g_phaseStartMs = 0;
unsigned g_budgetS = 0;
uint64_t g_lastPollMs = 0;

uint64_t NowMs() {
    using namespace std::chrono;
    return static_cast<uint64_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

void Enter(Phase p, unsigned budgetS, const char* what) {
    g_phase = p;
    g_phaseStartMs = NowMs();
    g_budgetS = budgetS;
    g_what = what;
}

bool BudgetOut(uint64_t now) { return now - g_phaseStartMs >= static_cast<uint64_t>(g_budgetS) * 1000; }

void Pass(const char* detail) {
    UE_LOGI("[CHAT-DRILL] %s PASS", g_role);
    RV::Say("chat-bubble", RV::Outcome::Pass, "%s", detail);
    ue_wrap::log::Flush();
    g_phase = Phase::Done;
}

void Fail(const std::string& why) {
    UE_LOGW("[CHAT-DRILL] %s FAIL: %s", g_role, why.c_str());
    RV::Say("chat-bubble", RV::Outcome::Fail, "%s", why.c_str());
    ue_wrap::log::Flush();
    g_phase = Phase::Done;
}

// A time bound says INVALID only: the drill could not measure, which is neither green nor red.
void AbortBudget() {
    UE_LOGW("[CHAT-DRILL] %s ABORT: INVALID, %s not reached in %u s", g_role, g_what, g_budgetS);
    RV::Say("chat-bubble", RV::Outcome::Invalid, "%s not reached in %u s", g_what, g_budgetS);
    g_phase = Phase::Done;
}

// Client 1's plate is in the host's snapshot: the puppet is on the host's screen.
bool PlateOnScreen() {
    static coop::nameplate::Snapshot snap;  // game thread only; too large to sit on the stack every poll
    coop::nameplate::GetSnapshot(snap);
    for (int i = 0; i < snap.count; ++i)
        if (snap.plates[i].slot == kPeerSlot) return true;
    return false;
}

bool SawGo() {
    bool seen = false;
    const std::function<void(const CF::RowView&)> scan = [&seen](const CF::RowView& r) {
        if (r.line.starts_with(kGoHead)) seen = true;
    };
    CF::ForEachRow(scan);
    return seen;
}

void StepHost(uint64_t now) {
    switch (g_phase) {
    case Phase::HostWaitReady: {
        if (now - g_lastPollMs < kPollMs) return;
        g_lastPollMs = now;
        // The bubble's emoji are the game's own brushes: the table is loaded by this step, not by the overlay's atlas.
        const ue_wrap::chat_emoji::BrushState st = ue_wrap::chat_emoji::BrushTable();
        if (st == ue_wrap::chat_emoji::BrushState::Off) {
            Fail("the game's emoji table gave no brush, so no shortcode is an emote");
            return;
        }
        if (st == ue_wrap::chat_emoji::BrushState::Ready && PlateOnScreen()) {
            // Armed before client 1 can say its line, for exactly that line: the probe judges nothing else.
            ui::nameplate_bubble::ArmProbe(kPeerSlot, kBubbleLine);
            coop::chat_sync::QueueSend(std::string(kGoHead));
            Enter(Phase::HostWaitSeen, kSeenWaitS, "client 1's bubble drawn past its pop-in");
            return;
        }
        if (BudgetOut(now)) AbortBudget();
        return;
    }
    case Phase::HostWaitSeen: {
        // The event: a tick showed client 1's bubble past its pop-in with the emoji table settled.
        const ui::nameplate_bubble::Probe pr = ui::nameplate_bubble::ReadProbe(kPeerSlot);
        if (!pr.seen) {
            if (BudgetOut(now)) AbortBudget();
            return;
        }
        char detail[96];
        std::snprintf(detail, sizeof(detail), "rows=%u emotes=%u effect-emotes=%u animated-runs=%u", pr.rows,
                      pr.emotes, pr.effectEmotes, pr.animatedRuns);
        UE_LOGI("[CHAT-DRILL] host bubble: %s", detail);
        if (pr.emotes == 0) { Fail(std::string("the bubble drew no emote: ") + detail); return; }
        if (pr.effectEmotes == 0) { Fail(std::string("the bubble drew no emote effect: ") + detail); return; }
        if (pr.animatedRuns == 0) { Fail(std::string("the bubble drew no animated run: ") + detail); return; }
        Pass(detail);
        return;
    }
    default:
        return;
    }
}

}  // namespace

void Tick(coop::net::Session* session) {
    const uint64_t now = NowMs();
    switch (g_phase) {
    case Phase::Ready: {
        const bool host = session->role() == coop::net::Role::Host;
        if (host ? !(coop::host_world_settle::Settled() && session->IsSlotWorldReady(kPeerSlot))
                 : !coop::dev::command_drill::ClientReady(session))
            return;
        if (host) {
            g_role = "host";
            coop::chat_sync::QueueSend(std::string(kLoadLine));
            Enter(Phase::HostWaitReady, kReadyWaitS, "the emoji table settled and client 1's plate on screen");
            return;
        }
        const unsigned peer = static_cast<unsigned>(coop::players::Registry::Get().LocalPeerId());
        static char role[8];
        std::snprintf(role, sizeof(role), "c%u", peer);
        g_role = role;
        if (static_cast<int>(peer) != kPeerSlot) {
            UE_LOGI("[CHAT-DRILL] %s bubble: no part for this client", g_role);
            g_phase = Phase::Done;
            return;
        }
        Enter(Phase::ClientWaitGo, kGoWaitS, "the host's go line");
        return;
    }
    case Phase::ClientWaitGo: {
        if (now - g_lastPollMs < kPollMs) return;
        g_lastPollMs = now;
        if (SawGo()) {
            coop::chat_sync::QueueSend(std::string(kBubbleLine));
            UE_LOGI("[CHAT-DRILL] %s BUBBLE SAID", g_role);
            ue_wrap::log::Flush();
            g_phase = Phase::Done;
            return;
        }
        if (BudgetOut(now)) AbortBudget();
        return;
    }
    case Phase::HostWaitReady:
    case Phase::HostWaitSeen:
        StepHost(now);
        return;
    case Phase::Done:
        return;
    }
}

void OnDisconnect() {
    ui::nameplate_bubble::DisarmProbes();
    g_phase = Phase::Ready;
    g_lastPollMs = 0;
}

}  // namespace coop::dev::chat_drill_bubble
