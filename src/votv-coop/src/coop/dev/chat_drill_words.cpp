// coop/dev/chat_drill_words.cpp -- see coop/dev/chat_drill_words.h.

#include "coop/dev/chat_drill_words.h"
#include "chat_drill_native_detail.h"

#include "coop/comms/chat_channels.h"
#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_sync.h"
#include "coop/comms/chat_table.h"
#include "coop/comms/chat_words.h"
#include "coop/dev/command_drill.h"
#include "coop/dev/drill_chat_pace.h"
#include "coop/dev/frame_gaps.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "harness/autotest/peer_signal.h"
#include "ui/chat/chat_bar.h"
#include "ui/window_filter.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <string>
#include <string_view>

namespace coop::dev::chat_drill_words {
namespace {

namespace CF = coop::chat_feed;
namespace CS = coop::chat_sync;
namespace CT = coop::chat_table;
namespace CW = coop::chat_words;
namespace ND = coop::dev::chat_drill_native::detail;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
using coop::chat_channels::Table;

constexpr const char* kTag = "chat-words";
constexpr uint16_t kNearbyMetres = 15;
constexpr uint16_t kMovedMetres = 20;
constexpr int      kPeerWaitS = 180;   // a wait on the other peer; past it the run could not measure

std::atomic<bool> g_started{false};
const char* g_role = "";

// The verdicts, each false so a step can `return` it.
bool Fail(const char* fmt, ...) {
    char why[240];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(why, sizeof why, fmt, ap);
    va_end(ap);
    UE_LOGW("[CHAT-DRILL] %s FAIL: %s", g_role, why);
    RV::Say(kTag, RV::Outcome::Fail, "%s", why);
    ue_wrap::log::Flush();
    return false;
}

bool Abort(const char* why) {
    UE_LOGW("[CHAT-DRILL] %s ABORT: INVALID, %s", g_role, why);
    RV::Say(kTag, RV::Outcome::Invalid, "%s", why);
    ue_wrap::log::Flush();
    return false;
}

// A helper of the native arm gave up and recorded why: the drill could not measure.
bool Gave() { return Abort(ND::ReasonText()); }

void Pass() {
    UE_LOGI("[CHAT-DRILL] %s PASS", g_role);
    ue_wrap::log::Flush();
}

// ---- what this peer holds, read on the game thread ----

struct Line {
    unsigned long long key = 0;
    uint16_t           channel = 0;
    std::string        tag;
};

// The newest row past `after` whose text behind the nick is `said`. Game thread.
bool Find(std::string_view said, unsigned long long after, Line* out = nullptr) {
    Line found;
    const std::function<void(const CF::RowView&)> fn = [&](const CF::RowView& r) {
        if (r.key <= after || r.key <= found.key || r.line != said) return;
        found = Line{r.key, r.channel, std::string(r.tag)};
    };
    CF::ForEachRow(fn);
    if (found.key == 0) return false;
    if (out) *out = std::move(found);
    return true;
}

unsigned long long NewestKey() {
    unsigned long long newest = 0;
    ND::Q([&] {
        const std::function<void(const CF::RowView&)> fn = [&](const CF::RowView& r) {
            if (r.key > newest) newest = r.key;
        };
        CF::ForEachRow(fn);
        return true;
    });
    return newest;
}

CS::Committed Committed() {
    CS::Committed c;
    ND::Q([&] { c = CS::LastCommitted(); return true; });
    return c;
}

ui::chat_bar::DrillView Bar() {
    ui::chat_bar::DrillView view;
    ND::Q([&] { view = ui::chat_bar::ReadForDrill(); return true; });
    return view;
}

// ---- the guest ----

// Types `text` and waits for the bar to hold `line`; its label is made in the same call.
bool Typed(const wchar_t* text, const char* line) {
    return ND::Type(text) && ND::WaitUntil("the typed text to reach the bar", [line] {
        return std::string(ui::chat_bar::ReadForDrill().line) == line;
    });
}

// The bar's label names the hearers of the table's row `row`.
bool LabelNames(size_t row, const char* step) {
    const ui::chat_bar::DrillView view = Bar();
    const std::string want = CW::Hearers(CT::Current()->rows[row]);
    if (view.labelShown && view.label == want) return true;
    return Fail("%s: the label reads '%s', not '%s'", step, view.label.c_str(), want.c_str());
}

// A fresh bar with `text` typed, its label naming row `row`; the bar is left closed.
bool LabelFor(const wchar_t* text, const char* line, size_t row, const char* step) {
    if (!ND::OpenBar() || !Typed(text, line)) return Gave();
    if (!LabelNames(row, step)) return false;
    return ND::CloseBar() || Gave();
}

bool Enter() { return ND::Press(VK_RETURN) || Gave(); }

bool BarCloses() { return ND::WithinFrames(120, [] { return !ui::chat_bar::IsOpen(); }); }

bool Labels() {
    return LabelFor(L"hi", "hi", 0, "a plain line") && LabelFor(L"! hi", "! hi", 1, "a signed line") &&
           LabelFor(L"!!!", "!!!", 0, "signs alone");
}

// `!hello` goes to Everyone as `hello`, drawn with that channel's name.
bool SignedSend(uint64_t& saidAtMs) {
    if (!ND::OpenBar() || !Typed(L"!hello", "!hello")) return Gave();
    if (!LabelNames(1, "before the signed send") || !Enter()) return false;
    if (!BarCloses()) return Fail("Enter did not close the bar");
    saidAtMs = ::GetTickCount64();
    PS::Mark("words-d-sent");
    Line row;
    if (!ND::WaitUntil("this peer's signed line to come back", [&] { return Find("hello", 0, &row); })) return Gave();
    const auto table = CT::Current();
    const std::string tag = CW::Name(table->rows[1]);
    if (row.channel != table->rows[1].id || row.tag != tag)
        return Fail("the signed line is in channel %u with the tag '%s', not %u with '%s'", row.channel, row.tag.c_str(),
                    table->rows[1].id, tag.c_str());
    return PS::Await("words-d-host", kPeerWaitS);
}

// The table changes under a typed line.
bool ChangeUnderALine(uint64_t saidAtMs) {
    if (!ND::OpenBar() || !Typed(L"hi", "hi")) return Gave();
    if (!LabelNames(0, "before the change")) return false;
    unsigned long long mark = NewestKey();
    PS::Mark("words-e-typed");
    if (!ND::WaitUntil("the host's moved channel", [] { return CT::Current()->rows[0].metres == kMovedMetres; },
                       kPeerWaitS * 1000))
        return Gave();
    bool told = false;
    ND::Q([&] { told = Find(CW::HostChangedText(), mark); return true; });
    if (!told) return Fail("no line says that the host changed the chat");
    if (!ND::Frames(3)) return Gave();
    if (!LabelNames(0, "after the change")) return false;
    const bool unconfirmed = Bar().unconfirmed;
    if (!Typed(L"x", "hix")) return Gave();
    const bool stillUnconfirmed = Bar().unconfirmed;

    // The host admits a client's chat at Source's rate (coop/dev/drill_chat_pace.h): a line said sooner is refused.
    while (::GetTickCount64() - saidAtMs < coop::dev::kTalkEveryMs) ::Sleep(50);
    mark = NewestKey();
    if (!Enter()) return false;
    if (!ND::WaitUntil("the first Enter to be answered",
                       [&] { return !ui::chat_bar::IsOpen() || Find(CW::LookAgainText(), mark); }))
        return Gave();
    if (!ND::BarOpen()) return Fail("the first Enter sent the line");
    const ui::chat_bar::DrillView held = Bar();
    if (std::string(held.line) != "hix") return Fail("the first Enter lost the line");
    if (!unconfirmed) return Fail("the change did not leave the bar unconfirmed");
    if (!stillUnconfirmed) return Fail("typing ended the unconfirmed state");
    if (held.unconfirmed) return Fail("the bar is still unconfirmed after the first Enter");
    PS::Mark("words-e-held");
    std::string committed;
    if (!PS::AwaitText("words-e-count", committed, kPeerWaitS)) return false;
    if (committed != "0") return Fail("the first Enter sent the line (the host committed %s)", committed.c_str());

    mark = NewestKey();
    if (!Enter()) return false;
    if (!BarCloses()) return Fail("the second Enter did not send the line");
    PS::Mark("words-e-sent");
    Line row;
    if (!ND::WaitUntil("this peer's line to the new channel", [&] { return Find("hix", mark, &row); })) return Gave();
    const uint16_t nearby = CT::Current()->rows[0].id;
    if (row.channel != nearby || !row.tag.empty())
        return Fail("the second Enter's line is in channel %u with the tag '%s', not %u with none", row.channel,
                    row.tag.c_str(), nearby);
    return PS::Await("words-e-host", kPeerWaitS);
}

// One channel that everyone hears has no label.
bool DefaultHasNoLabel() {
    if (!ND::OpenBar()) return Gave();
    if (!LabelNames(0, "before the default table")) return false;
    PS::Mark("words-f-open");
    if (!ND::WaitUntil("the host's default table", [] { return CT::Current()->rows.size() == 1; }, kPeerWaitS * 1000) ||
        !ND::Frames(3))
        return Gave();
    if (Bar().labelShown) return Fail("the label stays under the default table");
    return ND::CloseBar() || Gave();
}

void RunGuest() {
    if (!ND::WaitUntil("the host's two channels", [] {
            const auto table = CT::Current();
            return CT::FromHost() && table->rows.size() == 2 && table->rows[0].metres == kNearbyMetres;
        }, kPeerWaitS * 1000)) {
        Gave();
        return;
    }
    uint64_t saidAtMs = 0;
    if (!Labels() || !SignedSend(saidAtMs) || !ChangeUnderALine(saidAtMs) || !DefaultHasNoLabel()) return;
    Pass();
    RV::Say(kTag, RV::Outcome::Pass, "the label said who hears each line and each went there");
}

// ---- the host ----

// The host's table, set and sent. False, said, when it is refused.
bool Publish(Table table) {
    const bool set = ND::Q([&] {
        if (!CT::SetHost(std::move(table))) return false;
        CS::BroadcastTable();
        return true;
    });
    return set || Abort("the host's channel table was refused");
}

// Waits for the commit after `before`, then holds it to client 1's one line in `channel`.
bool OneLineFrom(uint32_t before, uint16_t channel) {
    if (!ND::WaitUntil("client 1's line to be committed", [before] { return CS::LastCommitted().count > before; }))
        return Gave();
    const CS::Committed c = Committed();
    if (c.count == before + 1 && c.slot == 1 && c.channel == channel) return true;
    return Fail("%u line(s) committed, the last from slot %u to channel %u, want one from slot 1 to channel %u",
                c.count - before, static_cast<unsigned>(c.slot), c.channel, channel);
}

bool HostLegs() {
    using coop::chat_channels::Word;
    Table table;
    table.rows.push_back({.word = Word::Nearby, .metres = kNearbyMetres, .overhead = true});
    table.rows.push_back({.word = Word::Everyone, .sign = '!', .overhead = true});
    if (!Publish(table)) return false;
    const uint16_t everyone = CT::Current()->rows[1].id;
    uint32_t before = Committed().count;

    if (!PS::Await("words-d-sent", kPeerWaitS) || !OneLineFrom(before, everyone)) return false;
    Line row;
    bool held = false;
    ND::Q([&] { held = Find("hello", 0, &row); return true; });
    const std::string tag = CW::Name(CT::Current()->rows[1]);
    if (!held || row.tag != tag)
        return Fail("the host's screen has the signed line: %d, with the tag '%s', want '%s'", held ? 1 : 0,
                    row.tag.c_str(), tag.c_str());
    PS::Mark("words-d-host");

    if (!PS::Await("words-e-typed", kPeerWaitS)) return false;
    before = Committed().count;
    const unsigned long long mark = NewestKey();
    Table moved = *CT::Current();
    moved.rows[0].metres = kMovedMetres;
    if (!Publish(std::move(moved))) return false;
    bool told = false;
    ND::Q([&] { told = Find(CW::HostChangedText(), mark); return true; });
    if (!told) return Fail("the host's screen does not say that it changed the chat");

    if (!PS::Await("words-e-held", kPeerWaitS)) return false;
    PS::Mark("words-e-count", std::to_string(Committed().count - before));
    if (!PS::Await("words-e-sent", kPeerWaitS) || !OneLineFrom(before, CT::Current()->rows[0].id)) return false;
    PS::Mark("words-e-host");

    return PS::Await("words-f-open", kPeerWaitS) && Publish(CT::DefaultTable());
}

DWORD WINAPI Thread(LPVOID arg) {
    const bool host = arg != nullptr;
    ND::Q([] {
        coop::dev::frame_gaps::Start();
        ui::window_filter::SetDrillForeground(true);
        return true;
    });
    ND::ClearReason();
    if (!host) RunGuest();
    else if (HostLegs()) Pass();
    ND::Q([] {
        ui::window_filter::SetDrillForeground(false);
        coop::dev::frame_gaps::Stop();
        return true;
    });
    return 0;
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (g_started.load()) return;
    const bool host = session->role() == coop::net::Role::Host;
    if (host ? !(coop::host_world_settle::Settled() && session->IsSlotWorldReady(1))
             : !coop::dev::command_drill::ClientReady(session))
        return;
    g_started.store(true);
    if (!host && coop::players::Registry::Get().LocalPeerId() != 1) return;
    g_role = host ? "host" : "c1";
    if (!PS::Begin(kTag)) return;
    const HANDLE thread = ::CreateThread(nullptr, 0, &Thread, host ? reinterpret_cast<LPVOID>(1) : nullptr, 0, nullptr);
    if (thread) ::CloseHandle(thread);
}

void OnDisconnect() { g_started.store(false); }

}  // namespace coop::dev::chat_drill_words
