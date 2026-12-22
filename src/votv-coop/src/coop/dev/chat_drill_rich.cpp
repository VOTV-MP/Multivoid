// coop/dev/chat_drill_rich.cpp -- see coop/dev/chat_drill_rich.h.

#include "coop/dev/chat_drill_rich.h"

#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_rich.h"
#include "coop/comms/chat_sync.h"
#include "coop/dev/command_drill.h"
#include "coop/dev/drill_chat_pace.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"

#include "ue_wrap/chat/emoji_brush.h"
#include "ue_wrap/core/log.h"
#include "ui/chat/chat_lines.h"
#include "ui/chat_line.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <string_view>

namespace coop::dev::chat_drill_rich {
namespace {

namespace CF = coop::chat_feed;
namespace CR = coop::chat_rich;
namespace CE = ue_wrap::chat_emoji;

// What client 1 says. The heads are what the host finds the lines by; the bodies are what the chat
// would parse. The long line is the head, one [shake] tag and a run of x longer than the cap leaves room for.
constexpr std::string_view kShortHead = "[chat-drill] c1 rich ";
constexpr std::string_view kShortTail = "[shake]hi :smile:";
constexpr std::string_view kLongHead = "[chat-drill] c1 long ";
constexpr std::string_view kShakeTag = "[shake]";
constexpr size_t kLongRun = 150;
static_assert(kLongHead.size() + kShakeTag.size() + kLongRun > CR::kMaxEffectBytes,
              "the long line must run past the cap");
static_assert(kLongHead.size() + kShakeTag.size() + kLongRun <= 203, "the long line must fit the chat's 203 bytes");

// The characters the long line's effect animates once the parser's cap has cut it (ASCII: a byte each).
constexpr unsigned kLongGlyphs = static_cast<unsigned>(CR::kMaxEffectBytes - kLongHead.size() - kShakeTag.size());
// The builder animates at most 96 characters of a line, so the long line alone spends a step's whole budget, and the
// short line's three have no room in that step.
static_assert(kLongGlyphs > ui::chat_line::kStepBudget, "the long line must be longer than a step's budget");

constexpr unsigned kWaitS = 60;       // the host's wait for a line to cross
constexpr unsigned kEmojiWaitS = 120; // the emoji table: the game's assets, then the bounded retries
constexpr unsigned kDrawWaitS = 30;   // an effect step that writes the long line
constexpr uint64_t kPollMs = 100;

enum class Phase : uint8_t { Ready, ClientSecond, HostWaitLines, HostWaitEmoji, HostWaitDraw, Done };

Phase g_phase = Phase::Ready;
bool g_isHost = false;
char g_role[16] = "host";
uint64_t g_phaseStartMs = 0;
unsigned g_budgetS = 0;
const char* g_what = "";
uint64_t g_lastScanMs = 0;
uint64_t g_secondAtMs = 0;
std::string g_short, g_long;  // the two lines as the host's feed holds them, once seen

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

void Pass() {
    UE_LOGI("[CHAT-DRILL] %s PASS", g_role);
    ue_wrap::log::Flush();
    g_phase = Phase::Done;
}

void Fail(const std::string& why) {
    UE_LOGW("[CHAT-DRILL] %s FAIL: %s", g_role, why.c_str());
    g_phase = Phase::Done;
}

void AbortBudget() {
    UE_LOGW("[CHAT-DRILL] %s ABORT: INVALID, %s not reached in %u s", g_role, g_what, g_budgetS);
    g_phase = Phase::Done;
}

bool InTable(std::string_view name, void*) { return CE::BrushFor(name) != nullptr; }

// The host's scan: the first row of each head, copied (the row's view ends with the callback).
void Scan() {
    static const std::function<void(const CF::RowView&)> fn = [](const CF::RowView& r) {
        if (g_short.empty() && r.line.starts_with(kShortHead)) g_short.assign(r.line);
        else if (g_long.empty() && r.line.starts_with(kLongHead)) g_long.assign(r.line);
    };
    CF::ForEachRow(fn);
}

// The long line's effect stops at the cap: its shaking text is the cap less the head and the tag, the
// rest draws plain, and every byte but the tag's is still there.
bool JudgeLong() {
    const auto segs = CR::Parse(g_long, 0, 0, nullptr, nullptr);
    size_t shake = 0, text = 0;
    for (const auto& s : segs) {
        if (s.kind != CR::Segment::Kind::Text) continue;
        text += s.text.size();
        if (s.shake) shake += s.text.size();
    }
    const size_t want = CR::kMaxEffectBytes - kLongHead.size() - kShakeTag.size();
    if (shake != want) {
        Fail("the long line's effect ran " + std::to_string(shake) + " bytes, the cap allows " +
             std::to_string(want));
        return false;
    }
    if (segs.empty() || segs.back().shake || segs.back().rainbow) {
        Fail("the long line's tail past the cap is not plain");
        return false;
    }
    if (text != g_long.size() - kShakeTag.size()) {
        Fail("the long line lost bytes: " + std::to_string(text) + " of " +
             std::to_string(g_long.size() - kShakeTag.size()));
        return false;
    }
    return true;
}

// "[chat-drill] c1 rich " plain, "hi " shaking, a shaking smile.
bool JudgeShort() {
    const auto segs = CR::Parse(g_short, 0, 0, &InTable, nullptr);
    const bool ok = segs.size() == 3 &&
        segs[0].kind == CR::Segment::Kind::Text && !segs[0].shake && !segs[0].rainbow && !segs[0].isNick &&
        segs[0].text == kShortHead &&
        segs[1].kind == CR::Segment::Kind::Text && segs[1].shake && segs[1].text == "hi " &&
        segs[2].kind == CR::Segment::Kind::Emote && segs[2].text == "smile" &&
        segs[2].emoteEffect == CR::EmoteEffect::Shake;
    if (!ok) {
        std::string why = "the rich line parsed into " + std::to_string(segs.size()) + " segments";
        for (size_t i = 0; i < segs.size() && i < 4; ++i) {
            why += (i == 0 ? ": " : ", ");
            why += segs[i].kind == CR::Segment::Kind::Emote ? "emote" : segs[i].shake ? "shaking text" : "text";
        }
        Fail(why);
    }
    return ok;
}

}  // namespace

void Tick(coop::net::Session* session) {
    const uint64_t now = NowMs();
    switch (g_phase) {
    case Phase::Ready: {
        g_isHost = session->role() == coop::net::Role::Host;
        if (g_isHost ? !(coop::host_world_settle::Settled() && session->IsSlotWorldReady(1))
                     : !coop::dev::command_drill::ClientReady(session))
            return;
        if (g_isHost) {
            std::snprintf(g_role, sizeof(g_role), "host");
            Enter(Phase::HostWaitLines, kWaitS, "client 1's two lines in the feed");
            return;
        }
        const unsigned peer = static_cast<unsigned>(coop::players::Registry::Get().LocalPeerId());
        std::snprintf(g_role, sizeof(g_role), "c%u", peer);
        if (peer != 1) {
            UE_LOGI("[CHAT-DRILL] %s rich: no part for this client", g_role);
            g_phase = Phase::Done;
            return;
        }
        std::string line(kShortHead);
        line += kShortTail;
        coop::chat_sync::QueueSend(line);
        g_secondAtMs = now + coop::dev::kTalkEveryMs;  // the host admits a client's chat at Source's rate
        g_phase = Phase::ClientSecond;
        return;
    }
    case Phase::ClientSecond: {
        if (now < g_secondAtMs) return;
        std::string line(kLongHead);
        line += kShakeTag;
        line.append(kLongRun, 'x');
        coop::chat_sync::QueueSend(line);
        g_phase = Phase::Done;
        return;
    }
    case Phase::HostWaitLines: {
        if (now - g_lastScanMs < kPollMs) return;
        g_lastScanMs = now;
        Scan();
        if (g_short.empty() || g_long.empty()) {
            if (BudgetOut(now)) AbortBudget();
            return;
        }
        // The cap's verdict does not wait for the emoji table: it needs no emote.
        if (!JudgeLong()) return;
        Enter(Phase::HostWaitEmoji, kEmojiWaitS, "the emoji table ready or off");
        return;
    }
    case Phase::HostWaitEmoji: {
        const CE::BrushState st = CE::BrushTable();
        if (st == CE::BrushState::Off) {
            Fail("the emoji table ended off");
            return;
        }
        if (st != CE::BrushState::Ready) {
            if (BudgetOut(now)) AbortBudget();
            return;
        }
        if (!JudgeShort()) return;
        // The revision counts the times the table became ready: an honest retry after a failed attempt adds none.
        const unsigned revision = CE::BrushRevision();
        const size_t names = CE::Names().size();
        UE_LOGI("[CHAT-DRILL] %s rich: emoji table ready, names=%zu loaded=%u", g_role, names, revision);
        if (names == 0 || revision != 1) {
            Fail("the emoji table became ready " + std::to_string(revision) + " times with " + std::to_string(names) +
                 " names, once with names expected");
            return;
        }
        Enter(Phase::HostWaitDraw, kDrawWaitS, "an effect step that writes the long line");
        return;
    }
    case Phase::HostWaitDraw: {
        // The event: an effect step has written a whole budget, which the long line does by itself; past the budget is a
        // step that wrote the short line after it, which only a lifted budget does.
        const unsigned peak = ui::chat_lines::EffectPeak();
        if (peak < ui::chat_line::kStepBudget) {
            if (BudgetOut(now)) AbortBudget();
            return;
        }
        UE_LOGI("[CHAT-DRILL] %s rich: animated characters in one step peak=%u budget=%u", g_role, peak,
                ui::chat_line::kStepBudget);
        if (peak > ui::chat_line::kStepBudget) {
            Fail("a step animated " + std::to_string(peak) + " characters, the budget is " +
                 std::to_string(ui::chat_line::kStepBudget));
            return;
        }
        Pass();
        return;
    }
    case Phase::Done:
        return;
    }
}

void OnDisconnect() {
    g_phase = Phase::Ready;
    g_lastScanMs = 0;
    g_secondAtMs = 0;
    g_short.clear();
    g_long.clear();
}

}  // namespace coop::dev::chat_drill_rich
