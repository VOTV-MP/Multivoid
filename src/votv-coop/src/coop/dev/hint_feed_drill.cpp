// coop/dev/hint_feed_drill.cpp -- see coop/dev/hint_feed_drill.h.

#include "coop/dev/hint_feed_drill.h"

#include "coop/comms/chat_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/world/profile.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

namespace coop::dev::hint_feed_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace HF = coop::hint_feed;
namespace CR = ::coop::config_registry;

constexpr const char* kTag = "hint_feed";
// A wait that its event never ends is INVALID past these, counted from the step's own start. The burst waits for the pacing's
// one-second window; the clear waits for the burst's row to leave the feed (ten seconds of life).
constexpr uint64_t kRowBoundMs = 20000;
constexpr uint64_t kClearBoundMs = 40000;

enum class Step { WaitWorld, Burst, WaitBurst, Switch, WaitSwitchOff, WaitSwitchOn, Popups, WaitClear, Cap, WaitCap, Done };

// The cap arm's lines all start with this, so its rows are told from the rows of any other line.
constexpr std::string_view kCapPrefix = "hint-feed-drill cap ";
constexpr const char* kBurstNames[3] = {"Hfa", "Hfb", "Hfc"};

// Game thread only, but the milestone may be said from another: an atomic.
std::atomic<bool> g_world{false};
Step              g_step = Step::WaitWorld;
uint64_t          g_stepMs = 0;
HF::Totals        g_base;
uint64_t          g_baseSeq = 0;

bool Armed() {
    static const bool s = coop::config::ResolveFlag(CR::rows::hint_feed_drill);
    return s;
}

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The two settings go back whatever the verdict says: the switch to its default (ResetValue), the game's own to on (the drill
// started only with it on).
void Restore() {
    coop::config::ResetValue(CR::rows::ui_events_as_popups);
    ue_wrap::profile::SetSettingsEnablePopups(true);
}

void Finish(RV::Outcome o, const char* fmt, ...) {
    Restore();
    char what[256];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    RV::Say(kTag, o, "%s", what);
    Go(Step::Done);
}

bool ChatHas(const std::string& text) {
    bool found = false;
    coop::chat_feed::ForEachRow([&](const coop::chat_feed::RowView& r) {
        if (r.line.find(text) != std::string_view::npos) found = true;
    });
    return found;
}

bool Past(uint64_t boundMs) { return ::GetTickCount64() - g_stepMs > boundMs; }

void SayBurst() {
    g_base = HF::Read();
    g_baseSeq = HF::NewestSeq();
    for (const char* who : kBurstNames) {
        HF::Style st;
        st.actor = who;
        HF::Say(std::string(who) + " joined the game", HF::Kind::Join, st);
    }
    Go(Step::WaitBurst);
}

// The burst's window is over when its first row is raised, and every row of it is raised in that one tick. Only the rows that
// name one of the three are the burst's; a row of another line (the own-join line, a real join, a refusal) is not counted.
void JudgeBurst() {
    int rows = 0;
    bool whole = false;
    HF::ForEachEmitted([&](const HF::EmittedRow& r) {
        if (r.seq <= g_baseSeq) return;
        const std::string_view text = r.text;
        int named = 0;
        for (const char* who : kBurstNames)
            if (text.find(who) != std::string_view::npos) ++named;
        if (named == 0) return;
        ++rows;
        if (named == 3) whole = true;
    });
    if (rows == 0) {
        if (Past(kRowBoundMs)) Finish(RV::Outcome::Invalid, "no row naming the burst's three players was raised within the bound");
        return;
    }
    if (rows == 1 && whole) {
        UE_LOGI("[HINT-FEED-DRILL] burst: three joins, one row naming all three");
        Go(Step::Switch);
    } else {
        Finish(RV::Outcome::Fail, "the burst of three joins made %d row(s)%s, expected one naming all three", rows,
               whole ? "" : " and none names all three");
    }
}

// An arm that sends the line to the chat: said while the settings route it there, judged at once, since the route is chosen at
// the call: the chat feed holds it, the hint feed was given nothing.
bool JudgeChatRoute(const char* arm, const std::string& text) {
    const HF::Totals before = HF::Read();
    HF::Say(text, HF::Kind::Presence);
    const HF::Totals after = HF::Read();
    const bool inChat = ChatHas(text);
    if (after.toChat == before.toChat + 1 && after.queued == before.queued && inChat) {
        UE_LOGI("[HINT-FEED-DRILL] %s: the line is in the chat and the hint feed was given nothing", arm);
        return true;
    }
    Finish(RV::Outcome::Fail, "%s: the line went to the chat %llu time(s), to the hint feed %llu time(s), and is %sin the chat feed",
           arm, static_cast<unsigned long long>(after.toChat - before.toChat),
           static_cast<unsigned long long>(after.queued - before.queued), inChat ? "" : "NOT ");
    return false;
}

void SayCap() {
    g_base = HF::Read();
    g_baseSeq = HF::NewestSeq();
    const HF::Kind kinds[5] = {HF::Kind::Join, HF::Kind::Leave, HF::Kind::Presence, HF::Kind::Refusal, HF::Kind::HostNotice};
    for (int i = 0; i < 5; ++i) HF::Say(std::string(kCapPrefix) + std::to_string(i + 1), kinds[i]);
    Go(Step::WaitCap);
}

// The five rows are all accounted for once each is raised or waiting; they are judged then, on the drill's own rows: three raised,
// three standing (the cap), two or more waiting. A row of another line raised meanwhile means the arm measured something else:
// INVALID.
void JudgeCap() {
    const HF::Totals t = HF::Read();
    int raised = 0;
    HF::ForEachEmitted([&](const HF::EmittedRow& r) {
        if (r.seq > g_baseSeq && r.text.substr(0, kCapPrefix.size()) == kCapPrefix) ++raised;
    });
    if (static_cast<uint64_t>(raised) + static_cast<uint64_t>(t.waiting) < 5) {
        if (Past(kRowBoundMs)) Finish(RV::Outcome::Invalid, "the five lines are not all raised or waiting within the bound");
        return;
    }
    const uint64_t others = (t.emitted - g_base.emitted) - static_cast<uint64_t>(raised);
    if (others > 0) {
        Finish(RV::Outcome::Invalid, "%llu row(s) of other lines were raised during the arm", static_cast<unsigned long long>(others));
        return;
    }
    if (raised == 3 && t.standing == 3 && t.waiting >= 2) {
        Finish(RV::Outcome::Pass, "a burst joins one row, both settings route to the chat, five lines leave three standing and two waiting");
    } else {
        Finish(RV::Outcome::Fail, "five lines left %d raised, %d standing and %d waiting, expected 3, 3 and at least 2", raised,
               t.standing, t.waiting);
    }
}

}  // namespace

void OnMilestone(const char* milestone) {
    if (!milestone) return;
    if (std::strcmp(milestone, "solo-world") == 0 || std::strcmp(milestone, "hosting") == 0 ||
        std::strcmp(milestone, "joined") == 0)
        g_world.store(true, std::memory_order_release);
}

void Tick() {
    if (!Armed() || g_step == Step::Done) return;
    switch (g_step) {
    case Step::WaitWorld: {
        if (!g_world.load(std::memory_order_acquire) || !coop::players::Registry::Get().Local()) return;
        bool popups = false;
        if (!ue_wrap::profile::ReadSettingsEnablePopups(popups)) {
            Finish(RV::Outcome::Invalid, "the profile's enablePopups cannot be read here");
            return;
        }
        if (!popups || !coop::config::ResolveFlag(CR::rows::ui_events_as_popups)) {
            Finish(RV::Outcome::Invalid, "a setting the drill needs on is off at the start (popups %d)", popups ? 1 : 0);
            return;
        }
        Go(Step::Burst);
        return;
    }
    case Step::Burst:     SayBurst(); return;
    case Step::WaitBurst: JudgeBurst(); return;
    // The wiring holds the switch's value and learns of a change on a later tick (the config layer's notification), so each change
    // is waited for on the value the wiring reports, not read off the ini and not timed.
    case Step::Switch:
        coop::config::SetValue(CR::rows::ui_events_as_popups, "0");
        Go(Step::WaitSwitchOff);
        return;
    case Step::WaitSwitchOff: {
        if (HF::ReadPolicy().switchOn) {
            if (Past(kRowBoundMs)) Finish(RV::Outcome::Invalid, "the wiring did not learn the switch was turned off within the bound");
            return;
        }
        const bool ok = JudgeChatRoute("switch", "hint-feed-drill switch off");
        coop::config::ResetValue(CR::rows::ui_events_as_popups);
        if (ok) Go(Step::WaitSwitchOn);
        return;
    }
    case Step::WaitSwitchOn:
        if (!HF::ReadPolicy().switchOn) {
            if (Past(kRowBoundMs)) Finish(RV::Outcome::Invalid, "the wiring did not learn the switch was put back within the bound");
            return;
        }
        Go(Step::Popups);
        return;
    case Step::Popups: {
        ue_wrap::profile::SetSettingsEnablePopups(false);
        const bool ok = JudgeChatRoute("popups", "hint-feed-drill popups off");
        ue_wrap::profile::SetSettingsEnablePopups(true);
        if (ok) Go(Step::WaitClear);
        return;
    }
    case Step::WaitClear: {
        const HF::Totals t = HF::Read();
        if (t.standing == 0 && t.waiting == 0) {
            Go(Step::Cap);
        } else if (Past(kClearBoundMs)) {
            Finish(RV::Outcome::Invalid, "the hint feed did not clear within the bound (%d standing, %d waiting)", t.standing,
                   t.waiting);
        }
        return;
    }
    case Step::Cap:     SayCap(); return;
    case Step::WaitCap: JudgeCap(); return;
    case Step::Done:    return;
    }
}

}  // namespace coop::dev::hint_feed_drill
