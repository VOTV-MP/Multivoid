// coop/dev/chat_drill_tabs.cpp -- see coop/dev/chat_drill_tabs.h.

#include "coop/dev/chat_drill_tabs.h"
#include "chat_drill_native_detail.h"

#include "coop/comms/chat_channels.h"
#include "coop/comms/chat_feed.h"
#include "coop/comms/chat_sync.h"
#include "coop/comms/chat_table.h"
#include "coop/comms/chat_tabs.h"
#include "coop/comms/chat_words.h"
#include "coop/dev/command_drill.h"
#include "coop/dev/frame_gaps.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "harness/autotest/peer_signal.h"
#include "ui/chat/chat_bar.h"
#include "ui/chat/chat_tab_strip.h"
#include "ui/window_filter.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <functional>
#include <string>
#include <string_view>

namespace coop::dev::chat_drill_tabs {
namespace {

namespace CF = coop::chat_feed;
namespace CS = coop::chat_sync;
namespace CT = coop::chat_table;
namespace CW = coop::chat_words;
namespace TB = coop::chat_tabs;
namespace ST = ui::chat_tab_strip;
namespace ND = coop::dev::chat_drill_native::detail;
namespace PS = harness::autotest::peer_signal;
namespace RV = coop::rig_verdict;
using coop::chat_channels::Preset;
using coop::chat_channels::Table;
using coop::chat_channels::Word;

constexpr const char* kTag = "chat-tabs";
constexpr int      kPeerWaitS = 180;   // a wait on the other peer; past it the run could not measure
constexpr int      kMainLines = 101;   // one past a tab's cap
constexpr DWORD    kPictureMs = 2000;  // the open tab stands still this long after its PICTURE line
constexpr size_t   kThird = 2;         // the preset's row with its own tab
constexpr const char* kThirdLine = "tabs-ooc";
constexpr const char* kRenamed = "Side talk";
constexpr const char* kLateLine = "tabs-side";   // the last one said in the third channel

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
    bool               retained = false;
};

// The newest row whose text behind the nick is `said`. Game thread.
bool Find(std::string_view said, Line* out = nullptr) {
    Line found;
    const std::function<void(const CF::RowView&)> fn = [&](const CF::RowView& r) {
        if (r.key <= found.key || r.line != said) return;
        found = Line{r.key, r.channel, r.retained};
    };
    CF::ForEachRow(fn);
    if (found.key == 0) return false;
    if (out) *out = found;
    return true;
}

bool Held(const std::string& said) {
    return ND::Q([&] { return Find(said); });
}

// The tag the chat's view built the row of `key` with. False when no row of it stands.
bool Drawn(unsigned long long key, std::string& tag) {
    const ND::Rows rows = ND::ReadRows();
    for (const auto* tier : {&rows.history, &rows.live}) {
        for (const ui::chat_lines::DrillRow& row : *tier) {
            if (row.key != key) continue;
            tag = row.tag;
            return true;
        }
    }
    return false;
}

CS::Committed Committed() {
    CS::Committed c;
    ND::Q([&] { c = CS::LastCommitted(); return true; });
    return c;
}

ST::DrillView Strip() {
    ST::DrillView view;
    ND::Q([&] { view = ST::ReadForDrill(); return true; });
    return view;
}

struct Reading {
    bool     drawn = false;
    uint16_t open = 0;
    int      unread = 0;   // of the tab asked for
};
Reading Tabs(uint16_t tab) {
    Reading r;
    ND::Q([&] {
        const TB::Model& tabs = TB::Now();
        r = Reading{tabs.Drawn(), tabs.Open(), tabs.Unread(tab)};
        return true;
    });
    return r;
}

// ---- the guest ----

// The bar's label names the hearers of the table's row `row`.
bool LabelNames(size_t row, const char* step) {
    ui::chat_bar::DrillView view;
    ND::Q([&] { view = ui::chat_bar::ReadForDrill(); return true; });
    const std::string want = CW::Hearers(CT::Current()->rows[row]);
    if (view.labelShown && view.label == want) return true;
    return Fail("%s: the label reads '%s', not '%s'", step, view.label.c_str(), want.c_str());
}

// The strip shows these two tabs' words with the tab `open` painted.
bool StripReads(const std::string& main, const std::string& third, int open, const char* step) {
    const ST::DrillView view = Strip();
    if (view.shown && view.labels.size() == 2 && view.labels[0] == main && view.labels[1] == third && view.open == open)
        return true;
    return Fail("%s: the strip shows %d tab(s), '%s' and '%s', the open one %d, not '%s', '%s', %d", step,
                view.shown ? static_cast<int>(view.labels.size()) : 0,
                view.labels.empty() ? "" : view.labels.front().c_str(),
                view.labels.size() < 2 ? "" : view.labels[1].c_str(), view.open, main.c_str(), third.c_str(), open);
}

// The history box the view shows now; a rebuild puts another in its place.
void* HistoryBox() { return ND::View().history; }

bool Rebuilt(void* before) {
    return ND::WaitUntil("the history to be built again", [before] {
        const ui::chat_lines::DrillView view = ui::chat_lines::ReadForDrill();
        return view.history != before && !view.rebuilding;
    });
}

struct Third {
    uint16_t           id = 0;
    std::string        name;          // as the preset's word reads here
    unsigned long long key = 0;       // of the host's line
};

// (a) two tabs, (b) a line in the third: shown with its tag while shut, and unread.
bool ShutChat(Third& third) {
    const auto table = CT::Current();
    third.id = table->rows[kThird].id;
    third.name = CW::Name(table->rows[kThird]);
    if (!ND::OpenBar() || !ND::Frames(3)) return Gave();
    if (!StripReads(CW::Name(table->rows[0]), third.name, 0, "a new table")) return false;
    if (!ND::CloseBar()) return Gave();
    PS::Mark("tabs-a-done");

    Line line;
    std::string tag;
    if (!ND::WaitUntil("the host's line of the third channel", [&] { return Find(kThirdLine, &line); },
                       kPeerWaitS * 1000) ||
        !ND::Frames(3))
        return Gave();
    third.key = line.key;
    if (!Drawn(third.key, tag)) return Fail("the shut chat does not show the line of the third channel");
    if (tag != third.name)
        return Fail("the shut chat's line has the tag '%s', not '%s'", tag.c_str(), third.name.c_str());
    const int unread = Tabs(third.id).unread;
    if (unread != 1) return Fail("the third tab holds %d unread, not 1", unread);
    return PS::Await("tabs-b-said", kPeerWaitS);
}

// (c) Tab on the empty line opens the third tab, (d) where `!a` is said as typed.
bool OwnTab(const Third& third) {
    const auto table = CT::Current();
    const std::string main = CW::Name(table->rows[0]);
    if (!ND::OpenBar() || !ND::Frames(3)) return Gave();
    if (!StripReads(main, third.name + " (1)", 0, "before the Tab")) return false;
    void* const before = HistoryBox();
    if (!ND::Press(VK_TAB)) return Gave();
    if (Tabs(third.id).open != third.id) return Fail("Tab on the empty line did not open the next tab");
    if (!Rebuilt(before) || !ND::Frames(3)) return Gave();
    if (!StripReads(main, third.name, 1, "in the third tab")) return false;
    const int unread = Tabs(third.id).unread;
    if (unread != 0) return Fail("the open tab holds %d unread", unread);
    std::string tag;
    if (!Drawn(third.key, tag)) return Fail("the open tab does not show its channel's line");
    if (!tag.empty()) return Fail("in its own tab the line has the tag '%s'", tag.c_str());
    if (!LabelNames(kThird, "in the third tab")) return false;
    UE_LOGI("[CHAT-DRILL] c1 PICTURE tabs");
    ::Sleep(kPictureMs);   // the capture's time; nothing is judged on it

    if (!ND::Type(L"!a") || !ND::WaitUntil("the typed text to reach the bar", [] {
            return std::string(ui::chat_bar::ReadForDrill().line) == "!a";
        }))
        return Gave();
    if (!LabelNames(kThird, "a sign in the third tab")) return false;
    if (!ND::Press(VK_RETURN)) return Gave();
    if (!ND::WithinFrames(120, [] { return !ui::chat_bar::IsOpen(); })) return Fail("Enter did not close the bar");
    PS::Mark("tabs-d-sent");
    Line line;
    if (!ND::WaitUntil("this peer's line to come back", [&] { return Find("!a", &line); })) return Gave();
    if (line.channel != third.id)
        return Fail("the line typed in the third tab is in channel %u, not %u", line.channel, third.id);
    return PS::Await("tabs-d-host", kPeerWaitS);
}

// (e) more than a tab's cap said in the main one. The last is judged once it is history, the first six being live.
bool Hundred() {
    PS::Mark("tabs-e-ready");
    const std::string last = "tabs-main " + std::to_string(kMainLines);
    if (!ND::WaitUntil("the last of the main tab's lines to become history", [&] {
            Line line;
            return Find(last, &line) && line.retained;
        }, kPeerWaitS * 1000))
        return Gave();
    if (!Held(kThirdLine)) return Fail("the line of the third channel left the store when the main tab filled");
    if (Held("tabs-main 1")) return Fail("the main tab holds more than its cap");
    return true;
}

// (f) a renamed channel, (g) one taken away, (h) the default table.
bool ChangedTables(const Third& third) {
    const std::string main = CW::Name(CT::Current()->rows[0]);
    if (!ND::OpenBar() || !ND::Frames(3)) return Gave();
    const Reading reopened = Tabs(third.id);
    if (reopened.open != third.id) return Fail("the bar did not reopen on the tab it was shut on");
    if (!StripReads(main + " (99+)", third.name, 1, "after the hundred lines")) return false;

    PS::Mark("tabs-f-open");
    if (!ND::WaitUntil("the host's renamed channel", [] {
            const auto table = CT::Current();
            return table->rows.size() > kThird && table->rows[kThird].name == kRenamed;
        }, kPeerWaitS * 1000) ||
        !ND::Frames(3))
        return Gave();
    if (Tabs(third.id).open != third.id) return Fail("the renamed channel's tab did not stay open");
    if (!StripReads(main + " (99+)", kRenamed, 1, "after the rename")) return false;
    std::string tag;
    if (!Drawn(third.key, tag) || !tag.empty()) return Fail("the renamed channel's tab lost its line, or tagged it");
    if (!LabelNames(kThird, "after the rename")) return false;

    void* const before = HistoryBox();
    PS::Mark("tabs-g-open");
    Line late;   // said in the third channel just before the host takes it away
    if (!ND::WaitUntil("the host's table without the third channel",
                       [&] { return CT::Current()->rows.size() == 2 && Find(kLateLine, &late); }, kPeerWaitS * 1000) ||
        !Rebuilt(before) || !ND::Frames(3))
        return Gave();
    const Reading gone = Tabs(third.id);
    if (gone.drawn || gone.open != CT::Current()->rows[0].id || Strip().shown)
        return Fail("the main tab is not the open and only one once the channel is gone");
    if (!Drawn(late.key, tag)) return Fail("the main tab does not hold the gone channel's last line");
    if (tag != kRenamed) return Fail("the gone channel's line has the tag '%s', not '%s'", tag.c_str(), kRenamed);
    // Its older lines came into a main tab already full.
    if (Held(kThirdLine)) return Fail("the main tab holds more than its cap once the gone channel's lines joined it");

    PS::Mark("tabs-h-open");
    if (!ND::WaitUntil("the host's default table", [] { return CT::Current()->rows.size() == 1; }, kPeerWaitS * 1000) ||
        !ND::Frames(3))
        return Gave();
    ui::chat_bar::DrillView view;
    ND::Q([&] { view = ui::chat_bar::ReadForDrill(); return true; });
    if (Strip().shown || view.labelShown) return Fail("the strip or the label stays under the default table");
    return ND::CloseBar() || Gave();
}

void RunGuest() {
    if (!ND::WaitUntil("the host's role-play table", [] {
            const auto table = CT::Current();
            return CT::FromHost() && table->rows.size() == kThird + 1 && table->rows[kThird].tab;
        }, kPeerWaitS * 1000)) {
        Gave();
        return;
    }
    Third third;
    if (!ShutChat(third) || !OwnTab(third) || !Hundred() || !ChangedTables(third)) return;
    Pass();
    RV::Say(kTag, RV::Outcome::Pass, "each tab showed, counted and kept its own lines, through a changed table");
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

// The host's own line to the channel `channel`; the commit it makes.
bool Say(uint16_t channel, const std::string& text, CS::Committed* out = nullptr) {
    const uint32_t before = Committed().count;
    ND::Q([&] { CS::QueueSend(channel, text); return true; });
    if (!ND::WaitUntil("the host's line to be committed", [before] { return CS::LastCommitted().count > before; }))
        return Gave();
    if (out) *out = Committed();
    return true;
}

bool HostLegs() {
    // The host may start hundreds of metres from the guest, and the main channel's lines must reach them.
    Table play = coop::chat_channels::RowsOf(Preset::RolePlay);
    play.rows[0].metres = coop::chat_channels::kMaxMetres;
    if (!Publish(std::move(play))) return false;
    const uint16_t main = CT::Current()->rows[0].id;
    const uint16_t third = CT::Current()->rows[kThird].id;

    if (!PS::Await("tabs-a-done", kPeerWaitS) || !Say(third, kThirdLine)) return false;

    const uint32_t before = Committed().count;
    PS::Mark("tabs-b-said");
    if (!PS::Await("tabs-d-sent", kPeerWaitS)) return false;
    if (!ND::WaitUntil("client 1's line to be committed", [before] { return CS::LastCommitted().count > before; }))
        return Gave();
    const CS::Committed c = Committed();
    if (c.count != before + 1 || c.slot != 1 || c.channel != third)
        return Fail("%u line(s) committed, the last from slot %u to channel %u, want one from slot 1 to channel %u",
                    c.count - before, static_cast<unsigned>(c.slot), c.channel, third);
    Line line;
    if (!ND::Q([&] { return Find("!a", &line); }) || line.channel != third)
        return Fail("the host's screen does not hold client 1's line in the third channel");
    PS::Mark("tabs-d-host");

    // The main channel is the one with metres: the case needs the guest within them.
    if (!PS::Await("tabs-e-ready", kPeerWaitS)) return false;
    for (int n = 1; n <= kMainLines; ++n) {
        CS::Committed said;
        if (!Say(main, "tabs-main " + std::to_string(n), &said)) return false;
        if (!(said.reached & (1u << 1))) return Abort("the guest stands out of the nearby channel's reach");
    }

    if (!PS::Await("tabs-f-open", kPeerWaitS)) return false;
    Table renamed = *CT::Current();
    renamed.rows[kThird].word = Word::None;
    renamed.rows[kThird].name = kRenamed;
    if (!Publish(std::move(renamed))) return false;

    if (!PS::Await("tabs-g-open", kPeerWaitS) || !Say(third, kLateLine)) return false;
    Table gone = *CT::Current();
    gone.rows.pop_back();
    if (!Publish(std::move(gone))) return false;

    return PS::Await("tabs-h-open", kPeerWaitS) && Publish(CT::DefaultTable());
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

}  // namespace coop::dev::chat_drill_tabs
