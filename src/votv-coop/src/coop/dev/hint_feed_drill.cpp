// coop/dev/hint_feed_drill.cpp -- see coop/dev/hint_feed_drill.h.

#include "coop/dev/hint_feed_drill.h"

#include "coop/comms/chat_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/session/rig_verdict.h"
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/world/hint_rows.h"
#include "ue_wrap/world/profile.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <string_view>

namespace coop::dev::hint_feed_drill {
namespace {

namespace RV = coop::rig_verdict;
namespace HF = coop::hint_feed;
namespace CR = ::coop::config_registry;
namespace H = ue_wrap::hint_rows;

constexpr const char* kTag = "hint_feed";
// A wait that its event never ends is INVALID past these, counted from the step's own start. The burst waits for the pacing's
// one-second window; the clear waits for the burst's row to leave the feed (ten seconds of life).
constexpr uint64_t kRowBoundMs = 20000;
constexpr uint64_t kClearBoundMs = 40000;

enum class Step { WaitWorld, WaitRows, Burst, WaitBurst, Switch, WaitChoice, WaitPopup, Popups, KindSet, KindWait, KindRow, WaitClear, Cap,
                  WaitCap, LayClear, LayMeasured, LayShown, Done };

// The layout arm: the line it raises, the drill's own ticks a step stands before it reads, and how far a row may stand
// from the place its settled width gives.
constexpr const char* kLayText = "hint-feed-drill layout";
constexpr uint32_t    kLayTicks = 5;
constexpr float       kLayOff = 2.f;
constexpr uint8_t     kCollapsed = 1;   // ESlateVisibility

constexpr size_t kKindCount = static_cast<size_t>(HF::Kind::kCount);
// Each kind's name and its player's row as this drill expects the wiring to read them, in the Kind's order.
constexpr const char* kKindNames[] = {"Join",       "Leave",       "Connecting", "Skin",       "SharedWork", "HostRest",
                                      "RuleChange", "PlayerCheat", "Refusal",    "HostNotice", "Confirm",    "Notice"};
constexpr const CR::EnumRow* kRowOfKind[] = {
    &CR::rows::ui_messages_joins,     &CR::rows::ui_messages_joins,       &CR::rows::ui_messages_connecting,
    &CR::rows::ui_messages_skins,     &CR::rows::ui_messages_shared_work, &CR::rows::ui_messages_host_rest,
    &CR::rows::ui_messages_rules,     &CR::rows::ui_messages_cheats,      &CR::rows::ui_messages_answers,
    &CR::rows::ui_messages_answers,   &CR::rows::ui_messages_answers,     &CR::rows::ui_messages_answers};
static_assert(std::size(kKindNames) == kKindCount && std::size(kRowOfKind) == kKindCount, "one of each per Kind");

// The kinds arm's choices, the popup last: the two that need no row are judged first.
struct Choice {
    const char* token;
    HF::Place   place;
};
constexpr Choice kChoices[] = {{"chat", HF::Place::Chat}, {"off", HF::Place::Hidden}, {"popup", HF::Place::Popup}};
constexpr size_t kLegCount = std::size(kChoices) * kKindCount;

// The cap arm's lines all start with this, so its rows are told from the rows of any other line.
constexpr std::string_view kCapPrefix = "hint-feed-drill cap ";
constexpr const char* kBurstNames[3] = {"Hfa", "Hfb", "Hfc"};

// Game thread only, but the milestone may be said from another: an atomic.
std::atomic<bool> g_world{false};
Step              g_step = Step::WaitWorld;
uint64_t          g_stepMs = 0;
HF::Totals        g_base;
uint64_t          g_baseSeq = 0;
size_t            g_leg = 0;       // the kinds arm's leg: the choice is g_leg / kKindCount, the kind g_leg % kKindCount
std::string       g_legText;       // the line the leg said
uint64_t          g_legSeq = 0;    // the newest row when it said it
ue_wrap::CachedObjRef g_panel;     // the hint panel, while the layout arm holds it collapsed
uint8_t               g_panelVis = 0;
ue_wrap::CachedObjRef g_row;       // the layout arm's row
uint32_t              g_ticks = 0;

bool Armed() {
    static const bool s = coop::config::ResolveFlag(CR::rows::hint_feed_drill);
    return s;
}

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
}

// The answers' row offers no way to hide them, so they have no `off` leg.
bool IsAnswer(HF::Kind k) {
    return k == HF::Kind::Refusal || k == HF::Kind::HostNotice || k == HF::Kind::Confirm || k == HF::Kind::Notice;
}

void ResetKindRows() {
    coop::config::ResetServerRowForSession(CR::rows::chat_skin_changes.row);
    for (size_t i = 0; i < kKindCount; ++i) coop::config::ResetValue(*kRowOfKind[i]);
}

// The drill's start: every kind a popup, whatever its row's default is.
void PutKindRows() {
    for (size_t i = 0; i < kKindCount; ++i) coop::config::SetValue(*kRowOfKind[i], "popup");
}

bool AllPopup() {
    for (size_t i = 0; i < kKindCount; ++i)
        if (HF::PlaceNow(static_cast<HF::Kind>(i)) != HF::Place::Popup) return false;
    return true;
}

// The hint panel as the layout arm found it; a no-op when the arm holds none.
void ShowPanel() {
    if (void* const panel = g_panel.Get()) ue_wrap::engine::SetWidgetVisibility(panel, g_panelVis);
    g_panel.Reset();
}

// The settings go back whatever the verdict says: the rows to their default (ResetValue), the game's own to on (the drill
// started only with it on), the panel to the visibility it had.
void Restore() {
    ShowPanel();
    ResetKindRows();
    ue_wrap::profile::SetSettingsEnablePopups(true);
}

void Finish(RV::Outcome o, const char* fmt, ...) {
    Restore();
    char what[320];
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
bool JudgeChatRoute(const char* arm, const std::string& text, HF::Kind kind) {
    const HF::Totals before = HF::Read();
    HF::Say(text, kind);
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

// Sets the leg's row to its choice; when no leg is left the rows go back and the feed is waited clear.
void SetKindLeg() {
    while (g_leg < kLegCount && kChoices[g_leg / kKindCount].place == HF::Place::Hidden &&
           IsAnswer(static_cast<HF::Kind>(g_leg % kKindCount)))
        ++g_leg;
    if (g_leg >= kLegCount) {
        PutKindRows();
        UE_LOGI("[HINT-FEED-DRILL] kinds: each kind went where each choice of its row says");
        Go(Step::WaitClear);
        return;
    }
    coop::config::SetValue(*kRowOfKind[g_leg % kKindCount], kChoices[g_leg / kKindCount].token);
    Go(Step::KindWait);
}

// Says the leg's line once the wiring holds the choice, and judges at the call where it was counted to have gone. A popup's
// row is raised later (KindRow).
void JudgeKindLeg() {
    const size_t i = g_leg % kKindCount;
    const HF::Kind kind = static_cast<HF::Kind>(i);
    const Choice& choice = kChoices[g_leg / kKindCount];
    if (HF::PlaceNow(kind) != choice.place) {
        if (Past(kRowBoundMs))
            Finish(RV::Outcome::Invalid, "the wiring did not learn %s's choice '%s' within the bound", kKindNames[i], choice.token);
        return;
    }
    g_legText = "hint-feed-drill kind " + std::to_string(i + 1) + " " + choice.token;
    const HF::Totals before = HF::Read();
    g_legSeq = HF::NewestSeq();
    HF::Say(g_legText, kind);
    const HF::Totals after = HF::Read();
    const uint64_t popup = after.byKind[i].popup - before.byKind[i].popup;
    const uint64_t chat = after.byKind[i].chat - before.byKind[i].chat;
    const uint64_t hidden = after.byKind[i].hidden - before.byKind[i].hidden;
    const uint64_t silenced = after.byKind[i].silenced - before.byKind[i].silenced;
    const uint64_t queued = after.queued - before.queued;
    const bool inChat = ChatHas(g_legText);
    const bool right = popup == (choice.place == HF::Place::Popup ? 1u : 0u) && chat == (choice.place == HF::Place::Chat ? 1u : 0u) &&
                       hidden == (choice.place == HF::Place::Hidden ? 1u : 0u) && silenced == 0 && queued == popup &&
                       inChat == (choice.place == HF::Place::Chat);
    if (!right) {
        Finish(RV::Outcome::Fail, "%s under '%s': counted popup %llu, chat %llu, hidden %llu, silenced %llu, queued %llu, %sin the chat",
               kKindNames[i], choice.token, static_cast<unsigned long long>(popup), static_cast<unsigned long long>(chat),
               static_cast<unsigned long long>(hidden), static_cast<unsigned long long>(silenced),
               static_cast<unsigned long long>(queued), inChat ? "" : "not ");
        return;
    }
    if (choice.place == HF::Place::Popup) {
        Go(Step::KindRow);
        return;
    }
    ++g_leg;
    Go(Step::KindSet);
}

// The popup leg's row, raised when the pacing gives it a place.
void JudgeKindRow() {
    if (HF::CountEmitted(g_legText, g_legSeq) == 0) {
        if (Past(kRowBoundMs))
            Finish(RV::Outcome::Invalid, "%s's popup row was not raised within the bound", kKindNames[g_leg % kKindCount]);
        return;
    }
    ++g_leg;
    Go(Step::KindSet);
}

void SayCap() {
    g_base = HF::Read();
    g_baseSeq = HF::NewestSeq();
    const HF::Kind kinds[5] = {HF::Kind::Join, HF::Kind::Leave, HF::Kind::Notice, HF::Kind::Refusal, HF::Kind::HostNotice};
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
        UE_LOGI("[HINT-FEED-DRILL] cap: three rows stand and two wait");
        Go(Step::LayClear);
    } else {
        Finish(RV::Outcome::Fail, "five lines left %d raised, %d standing and %d waiting, expected 3, 3 and at least 2", raised,
               t.standing, t.waiting);
    }
}

// Once the feed is clear: the panel is collapsed, so no layout pass reaches the rows in it, and one line is raised.
void SayLayout() {
    const HF::Totals t = HF::Read();
    if (t.standing != 0 || t.waiting != 0) {
        if (Past(kClearBoundMs))
            Finish(RV::Outcome::Invalid, "the hint feed did not clear for the layout arm (%d standing, %d waiting)", t.standing,
                   t.waiting);
        return;
    }
    void* const panel = H::Panel();
    const auto vis = panel ? ue_wrap::umg::WidgetVisibility(panel) : std::nullopt;
    if (!vis || !ue_wrap::engine::SetWidgetVisibility(panel, kCollapsed)) {
        Finish(RV::Outcome::Invalid, "the hint panel cannot be collapsed here");
        return;
    }
    g_panel.Set(panel);
    g_panelVis = *vis;
    g_row.Reset();
    g_legSeq = HF::NewestSeq();
    HF::Say(kLayText, HF::Kind::Notice);
    Go(Step::LayMeasured);
}

// The row is raised and the game has read its width (pos is set) with the panel still collapsed; then the panel is shown.
void JudgeLayMeasured() {
    if (!g_row.Raw()) {
        if (HF::CountEmitted(kLayText, g_legSeq) == 0) {
            if (Past(kRowBoundMs)) Finish(RV::Outcome::Invalid, "the layout arm's row was not raised within the bound");
            return;
        }
        void* const row = H::LastRow();
        if (H::Text(row).find(L"hint-feed-drill layout") == std::wstring::npos) {
            Finish(RV::Outcome::Invalid, "the hint panel's last row is not the layout arm's line");
            return;
        }
        g_row.Set(row);
        g_ticks = 0;
    }
    void* const row = g_row.Get();
    float pos = 0.f;
    if (!row || !H::Pos(row, pos)) {
        Finish(RV::Outcome::Invalid, "the layout arm's row went away before it was measured");
        return;
    }
    if (++g_ticks < kLayTicks || pos == 0.f) {
        if (Past(kRowBoundMs))
            Finish(RV::Outcome::Invalid, "the game did not read the row's width while the panel was collapsed");
        return;
    }
    ShowPanel();
    g_ticks = 0;
    Go(Step::LayShown);
}

// Shown again, the row has its settled width: `pos` must be the place that width gives.
void JudgeLayShown() {
    void* const row = g_row.Get();
    if (!row) {
        Finish(RV::Outcome::Invalid, "the layout arm's row went away before its width settled");
        return;
    }
    ue_wrap::FVector2D size{};
    float pos = 0.f;
    const bool read = H::Pos(row, pos) && ue_wrap::umg::WidgetDesiredSize(H::PartsOf(row).retainer, size) && size.X > 0.f;
    if (++g_ticks < kLayTicks || !read) {
        if (Past(kRowBoundMs))
            Finish(RV::Outcome::Invalid, "the row never got a width after the panel was shown again");
        return;
    }
    const float needs = H::kRowRight - (size.X + H::kRowPad);
    if (std::fabs(pos - needs) <= kLayOff) {
        Finish(RV::Outcome::Pass,
               "a burst joins one row, both settings route to the chat, each kind goes where its choice says, five lines leave three "
               "standing and two waiting, and a row no layout reached stands at pos %.1f, needs %.1f",
               pos, needs);
    } else {
        Finish(RV::Outcome::Fail, "the row was measured before it was laid out: pos %.1f, needs %.1f", pos, needs);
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
        if (!popups) {
            Finish(RV::Outcome::Invalid, "the game's own popups setting is off at the start");
            return;
        }
        // The host's rule over the skin lines is off by default.
        if (coop::config::SetForSession(CR::rows::chat_skin_changes, "1") == coop::config::SetResult::Refused &&
            !coop::config::ResolveFlag(CR::rows::chat_skin_changes)) {
            Finish(RV::Outcome::Invalid, "chat.skin_changes is off, and this peer cannot turn it on for the session");
            return;
        }
        PutKindRows();
        Go(Step::WaitRows);
        return;
    }
    case Step::WaitRows:
        if (AllPopup()) Go(Step::Burst);
        else if (Past(kRowBoundMs)) Finish(RV::Outcome::Invalid, "the wiring did not learn that every kind is a popup within the bound");
        return;
    case Step::Burst:     SayBurst(); return;
    case Step::WaitBurst: JudgeBurst(); return;
    // The wiring holds each kind's place and learns of a change on a later tick (the config layer's notification), so each change
    // is waited for on the place the wiring reports, not read off the ini and not timed.
    case Step::Switch:
        coop::config::SetValue(CR::rows::ui_messages_joins, "chat");
        Go(Step::WaitChoice);
        return;
    case Step::WaitChoice: {
        if (HF::PlaceNow(HF::Kind::Join) != HF::Place::Chat) {
            if (Past(kRowBoundMs)) Finish(RV::Outcome::Invalid, "the wiring did not learn the join lines go to the chat within the bound");
            return;
        }
        const bool ok = JudgeChatRoute("switch", "hint-feed-drill switch chat", HF::Kind::Join);
        coop::config::SetValue(CR::rows::ui_messages_joins, "popup");
        if (ok) Go(Step::WaitPopup);
        return;
    }
    case Step::WaitPopup:
        if (HF::PlaceNow(HF::Kind::Join) != HF::Place::Popup) {
            if (Past(kRowBoundMs)) Finish(RV::Outcome::Invalid, "the wiring did not learn the join lines are popups again within the bound");
            return;
        }
        Go(Step::Popups);
        return;
    case Step::Popups: {
        ue_wrap::profile::SetSettingsEnablePopups(false);
        const bool ok = JudgeChatRoute("popups", "hint-feed-drill popups off", HF::Kind::Notice);
        ue_wrap::profile::SetSettingsEnablePopups(true);
        if (ok) Go(Step::KindSet);
        return;
    }
    case Step::KindSet:  SetKindLeg(); return;
    case Step::KindWait: JudgeKindLeg(); return;
    case Step::KindRow:  JudgeKindRow(); return;
    case Step::WaitClear: {
        const HF::Totals t = HF::Read();
        if (t.standing == 0 && t.waiting == 0 && AllPopup()) {
            Go(Step::Cap);
        } else if (Past(kClearBoundMs)) {
            Finish(RV::Outcome::Invalid, "the hint feed did not clear within the bound (%d standing, %d waiting)", t.standing,
                   t.waiting);
        }
        return;
    }
    case Step::Cap:     SayCap(); return;
    case Step::WaitCap: JudgeCap(); return;
    case Step::LayClear:    SayLayout(); return;
    case Step::LayMeasured: JudgeLayMeasured(); return;
    case Step::LayShown:    JudgeLayShown(); return;
    case Step::Done:    return;
    }
}

}  // namespace coop::dev::hint_feed_drill
