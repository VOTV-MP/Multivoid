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

#include "ue_wrap/chat/emoji_sheet.h"
#include "ue_wrap/core/log.h"
#include "ui/chat_emotes.h"
#include "ui/chat_view.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace coop::dev::chat_drill_rich {
namespace {

namespace CF = coop::chat_feed;
namespace CR = coop::chat_rich;

// What client 1 says. The heads are what the host finds the lines by; the bodies are what the chat view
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
static_assert(kLongGlyphs > ui::chat_emotes::kAnimGlyphBudget, "the long line must be longer than the budget");

constexpr unsigned kWaitS = 60;      // the host's wait for a line to cross
constexpr unsigned kAtlasWaitS = 120; // the atlas: the game's assets, then the bounded retries
constexpr unsigned kDrawWaitS = 30;   // a frame that draws the long line
constexpr uint64_t kPollMs = 100;

enum class Phase : uint8_t { Ready, ClientSecond, HostWaitLines, HostWaitAtlas, HostWaitDraw, Done };

Phase g_phase = Phase::Ready;
bool g_isHost = false;
char g_role[16] = "host";
uint64_t g_phaseStartMs = 0;
unsigned g_budgetS = 0;
const char* g_what = "";
uint64_t g_lastScanMs = 0;
uint64_t g_secondAtMs = 0;
std::string g_short, g_long;  // the two lines as the host's feed holds them, once seen
unsigned g_cappedBefore = 0;  // the view's capped frames when this run began: the arm judges its own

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

bool InAtlas(std::string_view name, void* user) {
    const auto* atlas = static_cast<const ue_wrap::chat_emoji::Atlas*>(user);
    for (const auto& e : atlas->entries) {
        if (e.name.size() != name.size()) continue;
        bool same = true;
        for (size_t i = 0; i < name.size() && same; ++i) {
            const char a = e.name[i], b = name[i];
            const char la = (a >= 'A' && a <= 'Z') ? static_cast<char>(a + 32) : a;
            const char lb = (b >= 'A' && b <= 'Z') ? static_cast<char>(b + 32) : b;
            same = la == lb;
        }
        if (same) return true;
    }
    return false;
}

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
bool JudgeShort(const ue_wrap::chat_emoji::Atlas& atlas) {
    const auto segs = CR::Parse(g_short, 0, 0, &InAtlas, const_cast<ue_wrap::chat_emoji::Atlas*>(&atlas));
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
            ui::chat_view::ResetAnimPeak();
            g_cappedBefore = ui::chat_view::ReadAnimStats().cappedFrames;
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
        // The cap's verdict does not wait for the atlas: it needs no emote.
        if (!JudgeLong()) return;
        Enter(Phase::HostWaitAtlas, kAtlasWaitS, "the emoji atlas up or off");
        return;
    }
    case Phase::HostWaitAtlas: {
        const ui::chat_emotes::LoadStatus st = ui::chat_emotes::Status();
        if (st == ui::chat_emotes::LoadStatus::Off) {
            Fail("the emoji atlas ended off after " + std::to_string(ue_wrap::chat_emoji::LoadAttempts()) +
                 " load attempts");
            return;
        }
        if (st != ui::chat_emotes::LoadStatus::Ready) {
            if (BudgetOut(now)) AbortBudget();
            return;
        }
        const auto atlas = ue_wrap::chat_emoji::Snapshot();
        if (!atlas) return;  // the status is set after the snapshot: not reachable, but never dereferenced blind
        if (!JudgeShort(*atlas)) return;
        // Successes, not attempts: an honest retry after a failed first attempt is not a second extraction.
        const unsigned extracts = ue_wrap::chat_emoji::LoadsDone();
        const unsigned uploads = ui::chat_emotes::UploadCount();
        UE_LOGI("[CHAT-DRILL] %s rich: atlas extracts=%u uploads=%u emoji=%zu attempts=%u", g_role, extracts, uploads,
                atlas->entries.size(), ue_wrap::chat_emoji::LoadAttempts());
        if (extracts != 1 || uploads != 1) {
            Fail("the atlas loaded " + std::to_string(extracts) + " times and uploaded " +
                 std::to_string(uploads) + " times, once each expected");
            return;
        }
        Enter(Phase::HostWaitDraw, kDrawWaitS, "a frame that draws the long line");
        return;
    }
    case Phase::HostWaitDraw: {
        // The event: a frame drew the long line, either stopped at the budget (a capped frame since this arm
        // began) or past it (a frame that animated every glyph of the line, which only a lifted budget does).
        const ui::chat_view::AnimStats st = ui::chat_view::ReadAnimStats();
        const unsigned capped = st.cappedFrames - g_cappedBefore;
        if (capped == 0 && st.peakGlyphs < kLongGlyphs) {
            if (BudgetOut(now)) AbortBudget();
            return;
        }
        UE_LOGI("[CHAT-DRILL] %s rich: animated glyphs peak=%u budget=%u capped frames=%u", g_role, st.peakGlyphs,
                ui::chat_emotes::kAnimGlyphBudget, capped);
        if (st.peakGlyphs > ui::chat_emotes::kAnimGlyphBudget) {
            Fail("a frame animated " + std::to_string(st.peakGlyphs) + " glyphs, the budget is " +
                 std::to_string(ui::chat_emotes::kAnimGlyphBudget));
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
