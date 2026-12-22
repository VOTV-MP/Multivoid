// coop/dev/mod_settings_drill_server.cpp -- the mod-settings drill's server arm: the host's rows in the pause menu's Settings,
// judged at both peers of one run. A hosting row (server or host scope) stands in Multiplayer: Hosting, in Multiplayer: Co-op
// rules, or is Voice range in Multiplayer: Voice chat. See coop/dev/mod_settings_drill.h.
// The pause arm opens the pause menu's Settings (posted clicks) and hands over here once the sections stand in the shown screen. The
// judges count the screen's own list of every row (MS::DevRows), the hidden ones too, never the list of rows a person may change.
// HOST: every hosting row is shown and enabled, the Hosting and Co-op rules areas stand with their head lines; the voice range
// put to 3000 shows as 30 m; the holidays row shows the host's own choice while the session layer holds the set the game
// resolved; the open screen follows a change of the sleep row by the server-row path, not while the subscriber is switched off
// (the instrument's control), and again once it is on; Reset all leaves every hosting row and sets a row of ours back to its
// default. CLIENT: no hosting row is shown, the Hosting and Co-op rules areas are collapsed and Voice range alone is hidden in
// the Voice chat area, which stands, while a row of the client's own is shown and enabled; with the state function off (the
// control) Voice range and both areas are found shown; the row's own writer and a ServerSetting sent to the host leave the
// session's value; the search finds our rows by their words and never a hidden one, a cleared box brings the shown rows back,
// and "I'm feeling lucky" changes no value of ours. The run's PASS is the client's; the host ends on `server: HOST HALF DONE`.
// The red arm (mod_settings_drill_red=server) keeps the state function off for the whole run: the client's first judgment FAILs.

#include "mod_settings_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_pointer.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::server {
namespace {

namespace CF = coop::config;
namespace CR = coop::config_registry;
namespace RV = coop::rig_verdict;
namespace MS = ui::mod_settings;
namespace U  = ue_wrap::umg;
namespace calls = ui::mod_settings::calls;

constexpr const char* kVerdictTag = "mod-settings-server";

// Every wait is bounded from the step's own start and ends INVALID naming what it waited for.
constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kHoldMs = 2500;   // the window stands still for the runner's picture
constexpr int kFramesAfterPut = 3;   // a notify posted by a put reaches its subscriber within these

enum class Step {
    Begin,
    // host
    HostJudge, HostRange, HostHoliday, HostShot, HostFollowA, HostHold, HostFollowC, HostReset,
    // client
    ClientJudge, ClientControl, ClientShot, ClientDirect, ClientForged, ClientSearch, ClientLucky,
    Done
};

const char* StepWaits(Step s) {
    switch (s) {
    case Step::Begin:         return "the sections to stand with a session";
    case Step::HostJudge:     return "the host's rows to be applied";
    case Step::HostRange:     return "the voice range row to show the put value";
    case Step::HostHoliday:   return "the session layer to hold a resolved holiday set";
    case Step::HostShot:      return "the Hosting section to be scrolled into view for its picture";
    case Step::HostFollowA:   return "the sleep row to follow a change";
    case Step::HostHold:      return "the frames after a change with the subscriber off";
    case Step::HostFollowC:   return "the sleep row to follow a change with the subscriber on again";
    case Step::HostReset:     return "the game's Reset handler to run";
    case Step::ClientJudge:   return "the rows' states to be applied";
    case Step::ClientControl: return "the states to be applied again";
    case Step::ClientShot:    return "a section to be scrolled into view for its picture";
    case Step::ClientDirect:  return "the frames after the client's own write";
    case Step::ClientForged:  return "the frames after the message sent to the host";
    case Step::ClientSearch:  return "the search to be applied";
    case Step::ClientLucky:   return "the lucky button's handler to run";
    case Step::Done:          return "nothing";
    }
    return "?";
}

Step     g_step = Step::Begin;
uint64_t g_stepMs = 0;
int      g_frames = 0;
bool     g_scrollReq = false;
uint64_t g_holdUntil = 0;
coop::net::Session* g_session = nullptr;
std::vector<MS::SavedValue> g_saved;     // every entry's value before the run, put back at its end
int      g_sub = 0;                      // the sub-step inside a client leg or a host change
std::string g_a, g_b, g_c, g_first;      // the sleep values the host puts, and the one it had
std::string g_netstatsFlipped;
std::string g_sleepBefore;               // the client's own sleep value below the session, before its direct write
bool     g_wroteSleep = false;           // the client wrote it, so the end puts it back
uint32_t g_resetSeen = 0;
size_t   g_shownBefore = 0;
std::vector<std::string> g_hostingBefore;
std::vector<std::string> g_tokensBefore;

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_frames = 0;
    g_scrollReq = false;
    g_sub = 0;
}

// The sleep row's value on this install below the session, as it was before the client's own write, put back by the row's own
// path: its ini line is dropped when the value was the default, written as it was otherwise.
void PutSleepBack() {
    if (!g_wroteSleep) return;
    g_wroteSleep = false;
    const CR::Row* const row = CR::rows::world_sleep_speedup.row;
    if (CF::BelowSessionText(*row) == g_sleepBefore) return;
    if (g_sleepBefore == (row->defS ? row->defS : ""))
        CF::ResetServerRow(row);
    else
        CF::SetServerRow(row, g_sleepBefore.c_str());
}

// What either half leaves behind: the seams off, the search box empty, the sleep row and the install's rows as they were found.
void CleanUp() {
    ui::native_pointer::Release();
    MS::DevStatesOff(false);
    MS::DevServerRowsOff(false);
    MS::DevSetSearch(L"");
    PutSleepBack();
    if (!g_saved.empty()) {
        MS::Restore(g_saved);
        g_saved.clear();
    }
}

void Finish(RV::Outcome o, const char* what) {
    CleanUp();
    const char* word = o == RV::Outcome::Pass ? "PASS" : o == RV::Outcome::Fail ? "FAIL" : "INVALID";
    UE_LOGI("%s: VERDICT %s %s%s%s", kTag, kVerdictTag, word, what[0] ? " " : "", what);
    RV::Say(kVerdictTag, o, "%s", what);
    Go(Step::Done);
}

void FinishF(RV::Outcome o, const char* fmt, ...) {
    char buf[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    Finish(o, buf);
}

// ---- the judge: one reader of "shown" and "enabled", used for every row and both peers ----

bool IsHosting(const CR::Row* row) {
    CR::RowScope scope{};
    return CR::ScopeOf(row, scope) && (scope == CR::RowScope::Server || scope == CR::RowScope::Host);
}

bool VisibleWidget(void* w) {
    const std::optional<uint8_t> v = U::WidgetVisibility(w);
    return v && *v != 1 && *v != 2;   // ESlateVisibility Collapsed, Hidden
}

bool Shown(const CR::Row* row) { return VisibleWidget(MS::RowWidget(row)); }

bool Enabled(const CR::Row* row) {
    const std::optional<bool> e = U::WidgetIsEnabled(MS::Control(row));
    return e && *e;
}

bool AreaShown(const CR::Row* row) {
    const int s = MS::SectionOf(row);
    return s >= 0 && MS::SectionAreaShown(static_cast<size_t>(s));
}

// The areas of the two sections that hold only the host's rows, Hosting and Co-op rules: how many of them the screen shows.
int HostAreasShown() {
    return (AreaShown(CR::rows::net_max_players.row) ? 1 : 0) + (AreaShown(CR::rows::world_backrooms.row) ? 1 : 0);
}

bool HasHead(const CR::Row* row) {
    const int s = MS::SectionOf(row);
    std::wstring head;
    return s >= 0 && calls::GetText(MS::SectionHead(static_cast<size_t>(s)), L"TextBlock", L"GetText", head) && !head.empty();
}

struct Tally {
    size_t hosting = 0, hostingShown = 0, hostingEnabled = 0;
};

// Every hosting row the screen holds, hidden or not (the list is the screen's, not the rows a person may change).
Tally TallyHosting() {
    Tally t;
    for (const MS::LiveRow& r : MS::DevRows()) {
        if (!IsHosting(r.row)) continue;
        ++t.hosting;
        if (r.shown) ++t.hostingShown;
        if (r.shown && r.enabled) ++t.hostingEnabled;
    }
    return t;
}

// How many of our rows the screen shows now, each counted once.
size_t ShownRows() {
    size_t n = 0;
    const CR::Row* last = nullptr;
    for (const MS::LiveRow& r : MS::DevRows()) {
        if (r.row == last) continue;
        last = r.row;
        if (r.shown) ++n;
    }
    return n;
}

size_t AreasShown() {
    size_t n = 0;
    for (size_t s = 0; s < MS::SectionCount(); ++s)
        if (MS::SectionAreaShown(s)) ++n;
    return n;
}

std::string Widget(const CR::Row* row) {
    std::string t;
    return MS::WidgetValue(row, t) ? t : std::string("?");
}

std::string OwnHolidays() { return CF::ResolveStringBelowSession(CR::rows::world_holidays); }

// Moves a scroll request along for a picture; true once the section's header stands at the top and the hold is over.
bool ShotReady(size_t section, const char* name) {
    const char* why = "";
    switch (scroll::ToTop(MS::Scroll(), MS::SectionHeader(section), g_scrollReq, name, why)) {
    case Pace::Wait:    return false;
    case Pace::Invalid: FinishF(RV::Outcome::Invalid, "%s", why); return false;
    case Pace::Done:    break;
    }
    if (!g_holdUntil) {
        g_holdUntil = ::GetTickCount64() + kHoldMs;
        UE_LOGI("rig: SHOT %s", name);
    }
    if (::GetTickCount64() < g_holdUntil) return false;
    g_holdUntil = 0;
    return true;
}

// A value of the sleep row that is none of `not1`, `not2`.
std::string SleepOtherThan(const std::string& not1, const std::string& not2) {
    for (const char* v : {"host", "everyone", "never"})
        if (v != not1 && v != not2) return v;
    return "host";
}

std::string FlippedDefault(const CR::Row* row) { return row->defB ? "0" : "1"; }
std::string DefaultToken(const CR::Row* row) { return row->defB ? "1" : "0"; }

// Every row of ours as its config text and its widget's token, hidden ones too: what the lucky button must leave.
std::vector<std::string> RowTokens() {
    std::vector<std::string> out;
    for (const MS::LiveRow& r : MS::DevRows()) out.push_back(CF::EffectiveText(*r.row) + "|" + Widget(r.row));
    return out;
}

// The row's configured value as text, hosting rows only: what Reset all must leave.
std::vector<std::string> HostingValues() {
    std::vector<std::string> out;
    for (const MS::LiveRow& r : MS::DevRows())
        if (IsHosting(r.row)) out.push_back(CF::EffectiveText(*r.row));
    return out;
}


// ---- the legs ----

void Begin() {
    if (!MS::Built() || !MS::Screen()) return;
    // The session starts after the world does, and a client's rows arrive after it joined: the step waits (its bound says INVALID).
    const CF::SessionSide side = CF::SessionLayerSide();
    if (side == CF::SessionSide::None) return;
    if (side == CF::SessionSide::Client) {
        std::string held;
        // The host's rows come one per message: the two this arm reads must both have arrived.
        if (!CF::SessionLayerValue(CR::rows::world_holidays, held) || !CF::SessionLayerValue(CR::rows::world_sleep_speedup, held)) return;
        if (++g_frames < kFramesAfterPut) return;                            // the notice of its arrival reaches the screen
    }
    g_saved = MS::Snapshot();
    if (side == CF::SessionSide::Host) {
        g_first = CF::ResolveEnum(CR::rows::world_sleep_speedup);
        Go(Step::HostJudge);
        return;
    }
    if (RedNow() == RedArm::Server) {
        MS::DevStatesOff(true);   // the red arm: the state function never applies, so the client's judge must find shown rows
        MS::RefreshStates();
    }
    Go(Step::ClientJudge);
}

void HostJudge() {
    const Tally t = TallyHosting();
    if (t.hosting == 0) {
        Finish(RV::Outcome::Invalid, "the screen holds no hosting row to judge");
        return;
    }
    if (t.hostingShown != t.hosting || t.hostingEnabled != t.hosting || HostAreasShown() != 2) {
        FinishF(RV::Outcome::Fail, "at the host, %zu of %zu hosting rows are shown and %zu enabled, %d of the Hosting and Co-op "
                                   "rules areas are shown: all must be shown and enabled",
                t.hostingShown, t.hosting, t.hostingEnabled, HostAreasShown());
        return;
    }
    if (!HasHead(CR::rows::net_max_players.row) || !HasHead(CR::rows::world_backrooms.row)) {
        Finish(RV::Outcome::Fail, "the Hosting or the Co-op rules section has no head line at the host");
        return;
    }
    UE_LOGI("%s: server: host: %zu hosting rows shown and enabled, both areas stand, both head lines read", kTag, t.hosting);
    CF::SetServerRow(CR::rows::voice_distance_cm.row, "3000");
    Go(Step::HostRange);
}

void HostRange() {
    if (Widget(CR::rows::voice_distance_cm.row) != "3000") return;
    std::wstring label;
    calls::GetString(MS::Control(CR::rows::voice_distance_cm.row), L"ComboBoxString", L"GetSelectedOption", label);
    if (label.find(L"30") == std::wstring::npos) {
        Finish(RV::Outcome::Fail, "the voice range put to 3000 centimetres shows a label without 30");
        return;
    }
    UE_LOGI("%s: server: host: the range put to 3000 shows as '%s'", kTag, calls::Narrow(label).c_str());
    Go(Step::HostHoliday);
}

void HostHoliday() {
    std::string session;
    const std::string own = OwnHolidays();
    // The trap is armed once the session holds a set that is not the host's own choice (the game resolves "auto" to a set).
    if (!CF::SessionLayerValue(CR::rows::world_holidays, session) || session == own) return;
    const std::string shown = Widget(CR::rows::world_holidays.row);
    if (shown != own) {
        FinishF(RV::Outcome::Fail, "the host's holidays row shows a value that is not the host's own choice while the session holds a set");
        return;
    }
    UE_LOGI("%s: server: host: the holidays row shows the host's own choice while the session layer holds a set", kTag);
    Go(Step::HostShot);
}

void HostShot() {
    const int sec = MS::SectionOf(CR::rows::net_max_players.row);
    if (sec < 0 || !ShotReady(static_cast<size_t>(sec), "server-host")) return;
    g_a = SleepOtherThan(g_first, "");
    CF::SetServerRow(CR::rows::world_sleep_speedup.row, g_a.c_str());
    Go(Step::HostFollowA);
}

void HostFollowA() {
    if (Widget(CR::rows::world_sleep_speedup.row) != g_a) return;
    // The control: with the subscriber off, the next change does not reach the open screen.
    MS::DevServerRowsOff(true);
    g_b = SleepOtherThan(g_a, "");
    CF::SetServerRow(CR::rows::world_sleep_speedup.row, g_b.c_str());
    Go(Step::HostHold);
}

void HostHold() {
    if (++g_frames < kFramesAfterPut) return;
    if (Widget(CR::rows::world_sleep_speedup.row) != g_a) {
        Finish(RV::Outcome::Fail, "the sleep row followed a change while the subscriber was off: its following is not the subscriber's");
        return;
    }
    MS::DevServerRowsOff(false);
    g_c = SleepOtherThan(g_a, g_b);
    CF::SetServerRow(CR::rows::world_sleep_speedup.row, g_c.c_str());
    Go(Step::HostFollowC);
}

void HostFollowC() {
    if (Widget(CR::rows::world_sleep_speedup.row) != g_c) return;
    UE_LOGI("%s: server: host: the sleep row follows a change, holds still with the subscriber off, and follows again", kTag);
    g_hostingBefore = HostingValues();
    g_netstatsFlipped = FlippedDefault(CR::rows::ui_netstats.row);
    MS::Restore({{CR::rows::ui_netstats.row, g_netstatsFlipped}});
    g_resetSeen = MS::Seen().reset;
    if (!MS::DevPressReset()) {
        Finish(RV::Outcome::Invalid, "the game's Reset handler could not be called");
        return;
    }
    Go(Step::HostReset);
}

void HostReset() {
    if (MS::Seen().reset == g_resetSeen) return;
    if (HostingValues() != g_hostingBefore) {
        Finish(RV::Outcome::Fail, "Reset all changed a hosting row at the host");
        return;
    }
    if (CF::EffectiveText(*CR::rows::ui_netstats.row) != DefaultToken(CR::rows::ui_netstats.row) ||
        Widget(CR::rows::ui_netstats.row) != DefaultToken(CR::rows::ui_netstats.row)) {
        Finish(RV::Outcome::Fail, "Reset all did not send a row of ours back to its default at the host");
        return;
    }
    // Not a rig verdict: a PASS from either peer ends the run, and the client's half is still to come.
    CleanUp();
    UE_LOGI("%s: server: HOST HALF DONE hosting rows shown and enabled, the range reads 30 m, the holidays row shows the host's "
            "choice, the sleep row follows only through its subscriber, Reset all leaves the hosting rows", kTag);
    Go(Step::Done);
}

void ClientJudge() {
    Tally t = TallyHosting();
    if (t.hosting == 0) {
        Finish(RV::Outcome::Invalid, "the screen holds no hosting row to judge");
        return;
    }
    const CR::Row* own = CR::rows::nick_color.row;
    if (!Shown(own) || !Enabled(own)) {
        Finish(RV::Outcome::Invalid, "the client's own name colour row is not shown and enabled: the judge cannot tell enabled from not");
        return;
    }
    if (t.hostingShown != 0 || HostAreasShown() != 0) {
        FinishF(RV::Outcome::Fail, "at the client, %zu of %zu hosting rows are shown (Voice range %s) and %d of the Hosting and "
                                   "Co-op rules areas: none may be",
                t.hostingShown, t.hosting, Shown(CR::rows::voice_distance_cm.row) ? "among them" : "not among them",
                HostAreasShown());
        return;
    }
    if (!AreaShown(CR::rows::voice_distance_cm.row)) {
        Finish(RV::Outcome::Fail, "at the client, the Voice chat area is hidden along with Voice range: it must stand");
        return;
    }
    UE_LOGI("%s: server: client: none of %zu hosting rows is shown, the Hosting and Co-op rules areas are hidden, Voice range is "
            "hidden in a Voice chat area that stands, the name colour row is shown and enabled", kTag, t.hosting);
    Go(Step::ClientControl);
}

void ClientControl() {
    // The control: with the state function off, the same judge finds a hosting row shown, and the area; then on again, hidden.
    if (g_sub == 0) {
        MS::DevStatesOff(true);
        MS::RefreshStates();
        g_sub = 1;
        return;
    }
    if (g_sub == 1) {
        const Tally t = TallyHosting();
        if (!Shown(CR::rows::voice_distance_cm.row) || HostAreasShown() != 2) {
            Finish(RV::Outcome::Invalid, "with the state function off the judge still does not find Voice range and both areas shown: "
                                         "it cannot see them");
            return;
        }
        MS::DevStatesOff(false);
        MS::RefreshStates();
        g_sub = 2;
        return;
    }
    const Tally t = TallyHosting();
    if (t.hostingShown != 0 || HostAreasShown() != 0) {
        Finish(RV::Outcome::Fail, "the hosting rows did not hide again once the state function was on");
        return;
    }
    UE_LOGI("%s: server: client: the judge finds Voice range and both areas with the state function off, none with it on", kTag);
    Go(Step::ClientShot);
}

void ClientShot() {
    // The Connection section: the guest's screen goes from it to Custom content, past the two hidden sections.
    const int sec = MS::SectionOf(CR::rows::net_online_services.row);
    if (sec < 0 || !ShotReady(static_cast<size_t>(sec), "server-client")) return;
    g_first = CF::ResolveEnum(CR::rows::world_sleep_speedup);
    // Past the hiding: the row's own writer, called directly. It sets the client's own default and never the session's value.
    const std::string other = SleepOtherThan(g_first, "");
    g_sleepBefore = CF::BelowSessionText(*CR::rows::world_sleep_speedup.row);
    g_wroteSleep = true;
    CF::SetServerRow(CR::rows::world_sleep_speedup.row, other.c_str());
    Go(Step::ClientDirect);
}

void ClientDirect() {
    if (++g_frames < kFramesAfterPut) return;
    if (CF::ResolveEnum(CR::rows::world_sleep_speedup) != g_first) {
        Finish(RV::Outcome::Fail, "the client's direct write of a hosting row changed the value the session holds");
        return;
    }
    const std::string other = SleepOtherThan(g_first, "");
    coop::net::ServerSettingPayload p{};
    const char* key = CR::rows::world_sleep_speedup.row->key;
    p.keyLen = static_cast<uint8_t>(std::strlen(key));
    p.valueLen = static_cast<uint8_t>(other.size());
    std::memcpy(p.text, key, p.keyLen);
    std::memcpy(p.text + p.keyLen, other.data(), p.valueLen);
    if (!g_session || !g_session->SendReliableToSlot(0, coop::net::ReliableKind::ServerSetting, &p, 3 + p.keyLen + p.valueLen)) {
        Finish(RV::Outcome::Invalid, "the forged ServerSetting could not be sent to the host");
        return;
    }
    UE_LOGI("%s: server: client: a ServerSetting for the sleep row was sent to the host; the host's log must name its refusal", kTag);
    Go(Step::ClientForged);
}

void ClientForged() {
    if (++g_frames < kFramesAfterPut * 4) return;
    if (CF::ResolveEnum(CR::rows::world_sleep_speedup) != g_first) {
        Finish(RV::Outcome::Fail, "the client's session value of the sleep row changed after the message it sent");
        return;
    }
    PutSleepBack();   // the client's own value goes back as it was
    g_shownBefore = ShownRows();
    Go(Step::ClientSearch);
}

// One search leg: the text put in the game's search box and applied; the counts are judged one frame later.
struct Query {
    const wchar_t* text;
    const char* what;
};
const Query kQueries[] = {{L"volume of other", "the other players' volume"}, {L"FOV", "FOV"}, {L"backrooms", "a word of a hidden row"},
                          {L"copy to custom", "the Copy to Custom row"}, {L"", "cleared"}};

void ClientSearch() {
    if (g_sub >= std::size(kQueries)) {
        Go(Step::ClientLucky);
        return;
    }
    if (g_frames == 0) {
        if (!MS::DevSetSearch(kQueries[g_sub].text)) {
            Finish(RV::Outcome::Invalid, "the game's search box could not be written or its handler called");
            return;
        }
        g_frames = 1;
        return;
    }
    const size_t shown = ShownRows(), areas = AreasShown();
    const Query& q = kQueries[g_sub];
    bool ok = true;
    switch (g_sub) {
    case 0: ok = shown == 1 && Shown(CR::rows::voice_volume.row); break;
    case 1:
    case 2: ok = shown == 0 && areas == 0; break;
    case 3: ok = shown == 0 && areas == 1; break;   // no row of the table: the section stands for its button's row alone
    case 4: ok = shown == g_shownBefore; break;
    }
    if (!ok) {
        FinishF(RV::Outcome::Fail, "the search '%s' left %zu of our rows shown (areas shown %zu, before the search %zu)", q.what, shown,
                areas, g_shownBefore);
        return;
    }
    UE_LOGI("%s: server: client: the search '%s' leaves %zu of our rows shown", kTag, q.what, shown);
    ++g_sub;
    g_frames = 0;
}

void ClientLucky() {
    if (g_frames == 0) {
        g_tokensBefore = RowTokens();
        if (!game::Baseline(MS::Screen()) || !MS::DevPressLucky()) {
            Finish(RV::Outcome::Invalid, "the lucky button could not be pressed or the game's settings could not be read");
            return;
        }
        g_frames = 1;
        return;
    }
    std::string where;
    if (game::Compare(MS::Screen(), "after the lucky button", where) != Snap::Changed) {
        Finish(RV::Outcome::Invalid, "the lucky button changed no setting of the game, or they could not be read: the judge cannot see its effect");
        return;
    }
    if (RowTokens() != g_tokensBefore) {
        Finish(RV::Outcome::Fail, "the lucky button changed a value of one of our rows");
        return;
    }
    MS::DevPressBack();   // the game's own Back drops what the lucky button staged in the game's rows
    Finish(RV::Outcome::Pass, "client: no hosting row shown, both areas hidden (control: shown with the state function off), a direct write "
                              "and a sent ServerSetting leave the session's value, the search finds only rows of ours by their words, "
                              "and the lucky button changes none of them");
}

}  // namespace

void Feed(coop::net::Session* session) { g_session = session; }

void Tick() {
    if (g_step == Step::Done) return;
    if (g_stepMs == 0) g_stepMs = ::GetTickCount64();
    if (::GetTickCount64() - g_stepMs > kBoundMs && g_step != Step::HostShot && g_step != Step::ClientShot) {
        FinishF(RV::Outcome::Invalid, "timed out waiting for %s (step %d)", StepWaits(g_step), static_cast<int>(g_step));
        return;
    }
    switch (g_step) {
    case Step::Begin:         Begin(); break;
    case Step::HostJudge:     HostJudge(); break;
    case Step::HostRange:     HostRange(); break;
    case Step::HostHoliday:   HostHoliday(); break;
    case Step::HostShot:      HostShot(); break;
    case Step::HostFollowA:   HostFollowA(); break;
    case Step::HostHold:      HostHold(); break;
    case Step::HostFollowC:   HostFollowC(); break;
    case Step::HostReset:     HostReset(); break;
    case Step::ClientJudge:   ClientJudge(); break;
    case Step::ClientControl: ClientControl(); break;
    case Step::ClientShot:    ClientShot(); break;
    case Step::ClientDirect:  ClientDirect(); break;
    case Step::ClientForged:  ClientForged(); break;
    case Step::ClientSearch:  ClientSearch(); break;
    case Step::ClientLucky:   ClientLucky(); break;
    case Step::Done:          break;
    }
}

}  // namespace coop::dev::mod_settings_drill::detail::server
