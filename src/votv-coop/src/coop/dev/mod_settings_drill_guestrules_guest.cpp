// coop/dev/mod_settings_drill_guestrules_guest.cpp -- the guest's half of the mod-settings drill's guestrules arm (the
// steps and the host's half: mod_settings_drill_guestrules.cpp). In order, on his own Settings in the pause menu:
//   first  a row moved as soon as the screen is up, then the host changes another one: the choice stands;
//   one    with no right, no rule row and no head;
//   two    with both rights, all the rules moved at once, the cheats switch by the cursor last, and Apply by the cursor:
//          every rule stands on the host and his own file is as it was;
//   three  a row moved and not applied, the host changes it: the choice stands and the name says what it is now;
//   four   the right taken with the row moved: the rows go and the stage drops; given again, the values in force;
//   five   `multivoid.*` alone: the rule rows but no cheats row;
//   seven  he leaves and joins again holding the right: the page is right from its first opening, and four hand-sent
//          lines are refused (here, where his line budget is a new one);
//   eight  the host ends the game with a row moved: the stage drops and his own file is as it was. PASS.
// Reds: guest_rules_own_write (two), cheats_switch_wildcard (five), guest_rules_budget (two).

#include "mod_settings_drill_guestrules.h"

#include "coop/commands/command_sync.h"
#include "coop/config/config.h"
#include "coop/config/setting_words.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/net/session_serial.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/local_grants.h"
#include "coop/session/session_manager.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_pointer.h"
#include "ui/native_screen.h"
#include "ui/pause_menu_state.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine_save.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"
#include "ue_wrap/engine/world_identity.h"

#include <windows.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace coop::dev::mod_settings_drill::detail::guestrules {
namespace {

namespace CF = coop::config;
namespace CS = coop::command_sync;
namespace DC = coop::dev::drill_chat;
namespace G  = coop::permissions::grants;
namespace LG = coop::session::local_grants;
namespace MS = ui::mod_settings;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace U  = ue_wrap::umg;
namespace calls = ui::mod_settings::calls;

constexpr uint64_t kBoundMs = 60000;
constexpr uint64_t kRejoinBoundMs = 300000;   // a leave, a dial, a join and the screen opened again

// The page's own words, each a msgid the product code extracts.
constexpr const char* kForEveryone = "(for everyone)";
constexpr const char* kNow = "(now: %s)";

enum Guest : int {
    kUp, kFirstMove, kFirstHeld, kWaitHost, kOne, kBits, kSwitch, kApply, kApplied, kStand, kHostPage, kThreeStage, kThreeMoved,
    kFourGone, kFourBack, kFiveGone, kFive, kLeave, kDial, kRejoined, kRefused, kRestored, kEnded
};

Steps g_step;
Click g_click;
std::vector<std::string> g_own;          // every rule's own value before the run, in Rules() order
std::vector<MS::SavedValue> g_messages;  // the guest's own place for a changed rule's line
uint32_t g_applyCount = 0;
int  g_replies = 0;
bool g_observing = false;
bool g_dialed = false;
std::string g_wildCheats, g_wildHolidays;
std::string g_firstPick, g_firstOther;   // the token moved first, and the other row's value before the host changed it

void OnReply(std::string_view line) {
    ++g_replies;
    UE_LOGI("%s: guestrules: guest: the host answered '%s'", kTag, std::string(line.substr(0, 160)).c_str());
}

void Observe(bool on) {
    if (on == g_observing) return;
    g_observing = on;
    g_replies = 0;
    if (on)
        CS::AddReplyObserver(&OnReply);
    else
        CS::RemoveReplyObserver(&OnReply);
}

bool Holds(G::Projected bit) {
    return LG::AppliedSerial() == coop::net::session_serial::Current() && LG::Has(bit);
}
bool HoldsBoth() { return Holds(G::Projected::Rules) && Holds(G::Projected::CheatsSwitch); }

bool CheatRow(const CR::Row* row) {
    return row == CR::rows::net_cheats.row || row == CR::rows::net_allow_player_cheats.row;
}

bool AllHeld() {
    for (const CR::Row* row : Rules())
        if (!CF::SessionLayerHolds(row)) return false;
    return true;
}

// The first rule whose own value is not what it was, null when the file is as it was.
const CR::Row* OwnMoved() {
    size_t i = 0;
    for (const CR::Row* row : Rules())
        if (OwnText(row) != g_own[i++]) return row;
    return nullptr;
}

const CR::Row* AnyStaged() {
    std::string token;
    for (const CR::Row* row : Rules())
        if (MS::Staged(row, token)) return row;
    return nullptr;
}

bool HasHead() {
    const int s = MS::SectionOf(CR::rows::net_hunger_shared.row);
    std::wstring head;
    return s >= 0 && MS::SectionAreaShown(static_cast<size_t>(s)) &&
           calls::GetText(MS::SectionHead(static_cast<size_t>(s)), L"TextBlock", L"GetText", head) &&
           head.find(coop::roster_ledger::DisplayName(0)) != std::wstring::npos;
}

// The page of a trusted guest: every rule row but `without` shown and enabled, showing the value in force, under the head
// that names the host. False with the verdict said.
bool PageStands(const char* when, bool cheats) {
    for (const CR::Row* row : Rules()) {
        const bool want = cheats || !CheatRow(row);
        if (Shown(row) != want || (want && !Enabled(row))) {
            Finish(RV::Outcome::Fail, "%s: the row %s is %s and %s", when, row->key, Shown(row) ? "shown" : "hidden",
                   Enabled(row) ? "enabled" : "not enabled");
            return false;
        }
        if (want && !SameValue(row, Widget(row), InForce(row))) {
            Finish(RV::Outcome::Fail, "%s: the row %s shows '%s', in force is '%s'", when, row->key, Widget(row).c_str(),
                   InForce(row).c_str());
            return false;
        }
    }
    if (!HasHead()) {
        Finish(RV::Outcome::Fail, "%s: the Co-op rules section has no head line naming the host", when);
        return false;
    }
    return true;
}

bool PageEmpty(const char* when) {
    // Hidden rows mean something only on a screen that is up: one of the guest's own rows stands on it.
    if (!MS::Built() || !ui::pause_menu_state::IsPauseMenuOpen() || !Shown(CR::rows::ui_messages_rules.row)) {
        Finish(RV::Outcome::Invalid, "%s: the settings screen is not up", when);
        return false;
    }
    for (const CR::Row* row : Rules()) {
        if (!Shown(row)) continue;
        Finish(RV::Outcome::Fail, "%s: the rule row %s is shown", when, row->key);
        return false;
    }
    const int s = MS::SectionOf(CR::rows::net_hunger_shared.row);
    if (s >= 0 && MS::SectionAreaShown(static_cast<size_t>(s))) {
        Finish(RV::Outcome::Fail, "%s: the Co-op rules section stands", when);
        return false;
    }
    return true;
}

void Up() {
    if (!g_step.Settled(CF::SessionLayerSide() == CF::SessionSide::Client && AllHeld())) return;
    DC::Say(kSayUp);
    g_step.Go(kFirstMove);
}

// The first pick on this screen, before any server row has changed since it was opened.
void FirstMove() {
    if (!g_step.Settled(Holds(G::Projected::Rules))) return;
    const CR::Row* const radio = CR::rows::voice_radio_reach_all.row;
    g_firstPick = InForce(radio) == "1" ? "0" : "1";
    g_firstOther = InForce(CR::rows::chat_joins.row);
    std::string token;
    if (!Pick(radio, g_firstPick) || !MS::Staged(radio, token)) {
        Finish(RV::Outcome::Fail, "the first pick staged nothing");
        return;
    }
    DC::Say(kSayFirstMoved);
    g_step.Go(kFirstHeld);
}

void FirstHeld() {
    if (!g_step.Settled(InForce(CR::rows::chat_joins.row) != g_firstOther)) return;
    const CR::Row* const radio = CR::rows::voice_radio_reach_all.row;
    std::string token;
    if (!MS::Staged(radio, token) || token != g_firstPick || Widget(radio) != g_firstPick) {
        Finish(RV::Outcome::Fail, "the host changed another row and the first pick was dropped: staged '%s', shown '%s'",
               token.c_str(), Widget(radio).c_str());
        return;
    }
    // Picked back to the value in force: nothing is left staged.
    if (!Pick(radio, InForce(radio)) || AnyStaged()) {
        Finish(RV::Outcome::Fail, "the first row could not be put back");
        return;
    }
    DC::Say(kSayFirstStands);
    g_step.Go(kWaitHost);
}

void WaitHost() {
    if (!DC::SeenHas(kSayHostReady)) return;
    // The host's values come one per message: the last of them it set stands once these two do.
    const CR::Row* const sleep = CR::rows::world_sleep_speedup.row;
    const CR::Row* const cheats = CR::rows::net_cheats.row;
    if (InForce(sleep) != HostValue(sleep) || InForce(cheats) != HostValue(cheats)) return;
    if (!g_step.Settled(AllHeld())) return;
    for (const CR::Row* row : Rules()) {
        if (OwnText(row) != HostValue(row)) continue;
        if (row == CR::rows::world_holidays.row) continue;   // both by the date: the host's page is judged on that
        Finish(RV::Outcome::Invalid, "the guest's own value of %s is already the host's '%s'", row->key, HostValue(row).c_str());
        return;
    }
    g_own.clear();
    for (const CR::Row* row : Rules()) g_own.push_back(OwnText(row));
    for (const MS::SavedValue& v : MS::Snapshot())
        if (v.row == CR::rows::ui_messages_rules.row) g_messages.push_back(v);
    MS::Restore({{CR::rows::ui_messages_rules.row, "off"}});   // the line is still read, in the chat
    g_step.Go(kOne);
}

void One() {
    // The right of the first step may still be on its way out.
    if (!g_step.Settled(!Holds(G::Projected::Rules) && !Holds(G::Projected::CheatsSwitch))) return;
    if (!PageEmpty("with no right")) return;
    UE_LOGI("%s: guestrules: guest: with no right, no rule row and no head", kTag);
    DC::Say(kSayNoRight);
    g_step.Go(kBits);
}

void Bits() {
    if (!g_step.Settled(HoldsBoth())) return;
    if (!PageStands("with both rights", true)) return;
    const std::wstring everyone = coop::text::FromUtf8Lossy(l10n::T(kForEveryone));
    if (NameShown(CR::rows::voice_distance_cm.row).find(everyone) == std::wstring::npos ||
        NameShown(CR::rows::net_hunger_shared.row).find(everyone) != std::wstring::npos) {
        Finish(RV::Outcome::Fail, "\"(for everyone)\" is not beside a rule outside the Co-op rules section, or is inside it");
        return;
    }
    for (const CR::Row* row : Rules()) {
        if (row == CR::rows::net_cheats.row) continue;
        if (Pick(row, GuestPick(row))) continue;
        Finish(RV::Outcome::Fail, "the row %s cannot be picked", row->key);
        return;
    }
    MS::ExpandAreaOf(CR::rows::net_cheats.row);
    g_click.Reset();
    g_step.Go(kSwitch);
}

// The cheats switch by the cursor, last: off hides two of the rows moved above.
void Switch() {
    const char* why = "";
    switch (g_click.Press(MS::Control(CR::rows::net_cheats.row), true, "the cheats switch", why)) {
    case Pace::Wait:    return;
    case Pace::Invalid: Finish(RV::Outcome::Invalid, "%s", why); return;
    case Pace::Done:    g_step.Go(kApply); return;
    }
}

void Apply() {
    std::string token;
    if (!MS::Staged(CR::rows::net_cheats.row, token)) {
        if (PC::ClickHandled(g_click.aim)) {
            const char* const lost = PC::LostClick();
            Finish(lost ? RV::Outcome::Invalid : RV::Outcome::Fail, "%s",
                   lost ? lost : "the press on the cheats switch staged nothing");
        }
        return;
    }
    if (token != "0") {
        Finish(RV::Outcome::Fail, "the press on the cheats switch staged '%s'", token.c_str());
        return;
    }
    Observe(true);
    g_applyCount = MS::Seen().apply;
    g_click.Reset();
    g_step.Go(kApplied);
}

void Applied() {
    if (g_click.state < 3) {
        const char* why = "";
        const Pace p = g_click.Press(NS::DonorField(MS::Screen(), L"button_apply"), false, "Apply", why);
        if (p == Pace::Invalid) Finish(RV::Outcome::Invalid, "%s", why);
        return;
    }
    if (MS::Seen().apply == g_applyCount) {
        if (PC::ClickHandled(g_click.aim)) {
            const char* const lost = PC::LostClick();
            Finish(lost ? RV::Outcome::Invalid : RV::Outcome::Fail, "%s", lost ? lost : "the guest's Apply did not run");
        }
        return;
    }
    // Apply has run: whatever it writes on this install it has written.
    if (const CR::Row* const row = OwnMoved()) {
        Finish(RV::Outcome::Fail, "the guest's Apply wrote his own file at %s", row->key);
        return;
    }
    if (const CR::Row* const row = AnyStaged()) {
        Finish(RV::Outcome::Fail, "after Apply the row %s is still staged", row->key);
        return;
    }
    g_step.Go(kStand);
}

// Every rule stands on the host and the guest reads the line. A change that succeeds is answered by no line.
void Stand() {
    if (g_replies != 0) {
        Finish(RV::Outcome::Fail, "the host answered the guest's Apply with a line: a change was refused or dropped");
        return;
    }
    bool all = true;
    for (const CR::Row* row : Rules()) all = all && SameValue(row, InForce(row), GuestPick(row));
    if (!g_step.Settled(all && Announced())) return;
    if (const CR::Row* const row = OwnMoved()) {
        Finish(RV::Outcome::Fail, "the guest's own file moved at %s", row->key);
        return;
    }
    Observe(false);
    UE_LOGI("%s: guestrules: guest: all %zu rules stand on the host, his own file is as it was", kTag, Rules().size());
    DC::Say(kSayApplied);
    g_step.Go(kHostPage);
}

void HostPage() {
    const CR::Row* const cheats = CR::rows::net_cheats.row;
    if (!g_step.Settled(DC::SeenHas(kSayHostPage) && InForce(cheats) == "1" && Widget(cheats) == "1")) return;
    g_step.Go(kThreeStage);
}

void ThreeStage() {
    if (!Pick(CR::rows::world_sleep_speedup.row, "host")) {
        Finish(RV::Outcome::Fail, "the sleep row cannot be picked");
        return;
    }
    DC::Say(kSayStaged);
    g_step.Go(kThreeMoved);
}

void ThreeMoved() {
    const CR::Row* const sleep = CR::rows::world_sleep_speedup.row;
    if (!g_step.Settled(InForce(sleep) == "everyone")) return;
    std::string token;
    char now[160] = {};
    const std::string value = coop::config::setting_words::Words(sleep, "everyone");
    l10n::Fmt(now, sizeof(now), l10n::T(kNow), value.c_str());
    if (!MS::Staged(sleep, token) || token != "host" || Widget(sleep) != "host" ||
        NameShown(sleep).find(coop::text::FromUtf8Lossy(now)) == std::wstring::npos) {
        Finish(RV::Outcome::Fail, "the host changed a row the guest had moved: staged '%s', shown '%s', name '%ls', wanted %s", token.c_str(),
               Widget(sleep).c_str(), NameShown(sleep).c_str(), now);
        return;
    }
    DC::Say(kSayMoved);
    g_step.Go(kFourGone);
}

void FourGone() {
    if (!g_step.Settled(!Holds(G::Projected::Rules))) return;
    if (!PageEmpty("the right taken")) return;
    if (AnyStaged() || InForce(CR::rows::world_sleep_speedup.row) != "everyone") {
        Finish(RV::Outcome::Fail, "the right taken with a row moved: the stage stayed, or something was sent");
        return;
    }
    DC::Say(kSayGone);
    g_step.Go(kFourBack);
}

void FourBack() {
    if (!g_step.Settled(HoldsBoth())) return;
    if (!PageStands("the right given again", true)) return;
    const std::wstring now = coop::text::FromUtf8Lossy(l10n::T(kNow));
    if (NameShown(CR::rows::world_sleep_speedup.row).find(now.substr(0, now.find(L'%'))) != std::wstring::npos) {
        Finish(RV::Outcome::Fail, "the right given again: the sleep row still says what it is now");
        return;
    }
    DC::Say(kSayBack);
    g_step.Go(kFiveGone);
}

void FiveGone() {
    if (!g_step.Settled(!Holds(G::Projected::Rules))) return;
    DC::Say(kSayGoneAgain);
    g_step.Go(kFive);
}

void Five() {
    if (!g_step.Settled(Holds(G::Projected::Rules))) return;
    if (Holds(G::Projected::CheatsSwitch)) {
        Finish(RV::Outcome::Fail, "`multivoid.*` gave the cheats switch");
        return;
    }
    if (!PageStands("with multivoid.*", false)) return;
    g_step.Go(kLeave);
}

void Leave() {
    if (!g_step.Settled(true)) return;
    g_dialed = false;
    if (!ue_wrap::engine::ReturnToMainMenu()) {
        Finish(RV::Outcome::Invalid, "the return to the main menu could not be asked");
        return;
    }
    g_step.Go(kDial);
}

void Dial() {
    namespace WI = ue_wrap::world_identity;
    const coop::net::Session* const s = TheSession();
    if ((s && s->running()) || WI::CurrentWorldKind() != WI::WorldKind::Other) return;
    const std::string addr = CF::ResolveString(CR::rows::net_peer) + ":" + std::to_string(CF::ResolveInt(CR::rows::net_port));
    if (!coop::session_manager::ConnectDirect(addr)) return;
    UE_LOGI("%s: guestrules: guest: dialing the host again", kTag);
    g_step.Go(kRejoined);
    pause::Reopen();   // the arm opens the screen again after the join, and comes back here
}

void Rejoined() {
    if (!g_step.Settled(CF::SessionLayerSide() == CF::SessionSide::Client && AllHeld() && Holds(G::Projected::Rules))) return;
    if (!PageStands("after joining again", false)) return;
    g_wildCheats = InForce(CR::rows::net_cheats.row);
    g_wildHolidays = InForce(CR::rows::world_holidays.row);
    Observe(true);
    CS::Submit("set net.cheats 0");
    CS::Submit("set net.port " + std::to_string(CF::ResolveInt(CR::rows::net_port) + 1));   // not the host's port
    CS::Submit("set world.holidays a day for every swine");
    CS::Submit("set world.holidays_today halloween");
    g_step.Go(kRefused);
}

// Each of the four is answered, and none moves a value; the host judges its own side on the line said here.
void Refused() {
    const bool kept = InForce(CR::rows::net_cheats.row) == g_wildCheats && InForce(CR::rows::world_holidays.row) == g_wildHolidays;
    if (!kept) {
        Finish(RV::Outcome::Fail, "a hand-sent line the guest may not send moved a value");
        return;
    }
    if (!g_step.Settled(g_replies >= 4)) return;
    Observe(false);
    DC::Say(kSayRejoined);
    g_step.Go(kRestored);
}

void Restored() {
    if (!g_step.Settled(DC::SeenHas(kSayRestored))) return;
    const CR::Row* const radio = CR::rows::voice_radio_reach_all.row;
    if (!Pick(radio, InForce(radio) == "1" ? "0" : "1") || !AnyStaged()) {
        Finish(RV::Outcome::Fail, "a row could not be moved before the game ended");
        return;
    }
    DC::Say(kSayEnd);
    g_step.Go(kEnded);
}

void Ended() {
    if (!g_step.Settled(CF::SessionLayerSide() != CF::SessionSide::Client)) return;
    if (const CR::Row* const row = AnyStaged()) {
        Finish(RV::Outcome::Fail, "the host ended the game and %s is still staged", row->key);
        return;
    }
    if (const CR::Row* const row = OwnMoved()) {
        Finish(RV::Outcome::Fail, "the host ended the game and the guest's own file moved at %s", row->key);
        return;
    }
    Finish(RV::Outcome::Pass,
           "no right: no row; both rights: every rule changed on the host from his Settings, his file as it was; a row moved "
           "under him says so; a right taken drops the choice; multivoid.* opens no cheats switch; right after joining again; "
           "nothing staged once the game ended");
}

}  // namespace

void GuestCleanUp() {
    ui::native_pointer::Release();
    Observe(false);
    // What the red wrote into the guest's own file goes back while its door is still open.
    if (RedNow() == RedArm::GuestOwnWrite && !g_own.empty()) {
        size_t i = 0;
        for (const CR::Row* row : Rules()) {
            const std::string& was = g_own[i++];
            if (OwnText(row) != was) CF::SetServerRow(row, was.c_str());
        }
    }
    MS::DevPageWritesOwnFile(false);
    CF::DevOpenClientDoor(false);
    MS::DevDropStage();
    if (!g_messages.empty()) {
        MS::Restore(g_messages);
        g_messages.clear();
    }
}

void GuestTick() {
    if (Done()) return;
    if (g_step.ms == 0) {
        g_step.ms = ::GetTickCount64();
        if (RedNow() == RedArm::GuestOwnWrite) {
            MS::DevPageWritesOwnFile(true);
            CF::DevOpenClientDoor(true);
        }
    }
    if (DC::SeenHas(kSayFailed)) {
        Finish(RV::Outcome::Invalid, "the host's half failed");
        return;
    }
    const uint64_t bound = g_step.at == kRejoined || g_step.at == kDial ? kRejoinBoundMs : kBoundMs;
    if (::GetTickCount64() - g_step.ms > bound) {
        Finish(RV::Outcome::Invalid, "the guest timed out at step %d", g_step.at);
        return;
    }
    switch (g_step.at) {
    case kUp:          Up(); break;
    case kFirstMove:   FirstMove(); break;
    case kFirstHeld:   FirstHeld(); break;
    case kWaitHost:    WaitHost(); break;
    case kOne:         One(); break;
    case kBits:        Bits(); break;
    case kSwitch:      Switch(); break;
    case kApply:       Apply(); break;
    case kApplied:     Applied(); break;
    case kStand:       Stand(); break;
    case kHostPage:    HostPage(); break;
    case kThreeStage:  ThreeStage(); break;
    case kThreeMoved:  ThreeMoved(); break;
    case kFourGone:    FourGone(); break;
    case kFourBack:    FourBack(); break;
    case kFiveGone:    FiveGone(); break;
    case kFive:        Five(); break;
    case kLeave:       Leave(); break;
    case kDial:        Dial(); break;
    case kRejoined:    Rejoined(); break;
    case kRefused:     Refused(); break;
    case kRestored:    Restored(); break;
    case kEnded:       Ended(); break;
    }
}

}  // namespace coop::dev::mod_settings_drill::detail::guestrules
