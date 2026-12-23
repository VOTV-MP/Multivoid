// coop/dev/pause_players_drill_rights_guests.cpp -- the guests' side of the rights arm (pause_players_drill_rights.cpp): the
// helper, who is given the rights and acts by them, and the second guest, who is brought, burned, kicked and then forges
// his own bits. A guest thrown out reads the end's own window, dials the host again in the same process and says so. Red
// rights_told_off_red: the helper's told lines are off. See coop/dev/pause_players_drill.h.

#include "pause_players_drill_rights.h"

#include "coop/commands/command_dispatcher.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/creatures/npc_sync.h"
#include "coop/dev/drill_chat.h"
#include "coop/net/session.h"
#include "coop/permissions/rights_lines.h"
#include "coop/permissions/rights_told.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/join_progress.h"
#include "coop/session/local_grants.h"
#include "coop/session/session_manager.h"
#include "coop/session/teleport_client.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_dialog.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_save.h"
#include "ue_wrap/engine/world_identity.h"

#include <string>
#include <string_view>

namespace coop::dev::pause_players_drill::detail {
namespace {

namespace DC  = coop::dev::drill_chat;
namespace Dev = ui::pause_players::dev;
namespace G   = coop::permissions::grants;
namespace LG  = coop::session::local_grants;
namespace M   = ui::pause_players::model;
namespace ND  = ui::native_dialog;
namespace R   = coop::permissions::rights;
namespace RT  = coop::permissions::rights_told;
namespace RV  = coop::rig_verdict;

// The page's own words, which the drill compares; each is a msgid the product code extracts.
constexpr const char* kLetsYou = "The host lets you: %s.";
constexpr const char* kMayNow = "You may now: %s.";
constexpr const char* kAsksConfirm = "Ban and the crematorium ask to confirm.";
constexpr const char* kConfirmCremate = "Confirm crematorium";
constexpr const char* kMayNoLonger = "You may no longer: %s.";
constexpr const char* kDoesNotLetYou = "The host does not let you: %s.";
constexpr const char* kMay = "You may: %s.";
constexpr const char* kMayNot = "You may not: %s.";
constexpr const char* kKickedWords = "You were kicked.";
constexpr const char* kByWords = "By \"%1$s\"";

enum Band : int { kBandTp, kBandTphere, kBandRestore, kBandCremate, kBandKick, kBandBan, kBandStuck };
constexpr float kBroughtWithinCm = 600.f;

std::string g_helperNick;    // the second guest: the name the end's text must hold
uint64_t g_orders0 = 0;      // and the host's teleport orders applied before the bring
uint32_t g_said0 = 0;        // the helper: the told lines before he left
unsigned g_joined0 = 0;      // the joins before this peer left or was thrown out
bool g_dialed = false;

bool Has(const char* token) {
    const R::Line* const line = R::Find(token);
    return line && LG::Has(line->bit);
}

std::string Phrase(const char* token) {
    const R::Line* const line = R::Find(token);
    return line && line->phrase ? l10n::T(line->phrase) : "";
}

std::string Said(const char* format, const std::string& list) {
    char line[1024];
    return l10n::Fmt(line, sizeof(line), format, list.c_str()) < 0 ? std::string() : std::string(line);
}

// The words of a translated sentence that stand before its list.
std::string Before(const char* format) {
    const std::string_view f(format);
    return std::string(f.substr(0, f.find("%s")));
}

bool Holds(const std::wstring& text, const std::string& part) {
    return !part.empty() && text.find(Wide(part.c_str())) != std::wstring::npos;
}

// ---- the page on a guest ----------------------------------------------------------------------------------------------

const M::Entry* RowOfSlot(int slot) { return M::At(M::RankOfSlot(slot)); }

// Arg() is the slot whose card is pressed.
Res Pick() {
    const int slot = Arg()[0] - '0';
    const M::Entry* const e = RowOfSlot(slot);
    if (!e) return Res::Wait;
    if (Press(Dev::CardButton(M::RankOfSlot(slot)), "a player's card") == Res::Wait) return Res::Wait;
    if (M::PickedNo() != e->playerNo) {
        Fail("the press on a player's card did not pick that player");
        return Res::Wait;
    }
    return Res::Done;
}

// Whether the picked row's buttons that act on another player stand as `want`; says the FAIL otherwise.
bool Buttons(const char* when, bool kick, bool bring, bool cremate) {
    if (Dev::BandShown(kBandKick) == kick && Dev::BandShown(kBandTphere) == bring &&
        Dev::BandShown(kBandCremate) == cremate && !Dev::BandShown(kBandBan))
        return true;
    FinishF(RV::Outcome::Fail, "%s: kick %d, bring %d, crematorium %d, ban %d", when, Dev::BandShown(kBandKick) ? 1 : 0,
            Dev::BandShown(kBandTphere) ? 1 : 0, Dev::BandShown(kBandCremate) ? 1 : 0, Dev::BandShown(kBandBan) ? 1 : 0);
    return false;
}

// The grant bits this machine holds, as the host writes them.
uint32_t HeldBits() {
    uint32_t bits = 0;
    for (uint32_t i = 0; i < static_cast<uint32_t>(G::Projected::Count); ++i)
        if (LG::Has(static_cast<G::Projected>(i))) bits |= 1u << i;
    return bits;
}

// ---- the helper -----------------------------------------------------------------------------------------------------

Res HelperArm() {
    if (g_arm == "rights_told_off" && g_red) RT::DevSetOff(true);
    return Res::Done;
}

// The second guest's row picked, before the host gave anything. What a run that died left was told at the join, and its
// bits go after the host's word that it is cleared, so they are waited for and the lines said so far are not counted.
Res HelperClean() {
    const bool left = DC::SeenHas(kLeftOver);
    if (left && (HeldBits() & R::ToldBits()) != R::UsualBits()) return Res::Wait;
    if (!Buttons("before any right is given, on a guest's row", false, false, false)) return Res::Wait;
    if (Holds(Dev::DescLine(), Before(l10n::T(kLetsYou))) || !Dev::OwnRightsLine().empty() ||
        (!left && RT::DevSaidCount() != 0)) {
        FinishF(RV::Outcome::Fail, "before any right is given: the pane, the own row or %u told line(s) speak of one",
                RT::DevSaidCount());
        return Res::Wait;
    }
    return Res::Done;
}

// Arg() is the line just given. The bit and its told line arrive in one write, so the line is judged as the bit reads.
Res Told() {
    if (!Has(Arg())) return Res::Wait;
    const std::string want = Said(l10n::T(kMayNow), Phrase(Arg()));
    if (RT::DevSaidCount() == 0 || RT::DevLastSaid().find(want) == std::string::npos) {
        FinishF(RV::Outcome::Fail, "%s was given and the guest was not told (%u line(s) said)", Arg(), RT::DevSaidCount());
        return Res::Wait;
    }
    return Res::Done;
}

Res ButtonsOnOther() {
    if (!Buttons("with kick, bring and the crematorium, on a guest's row", true, true, true)) return Res::Wait;
    if (!Holds(Dev::DescLine(), Phrase("kick")) ||
        !Holds(Dev::DescLine(), l10n::T(kAsksConfirm))) {
        Fail("the pane does not name the acts this guest has");
        return Res::Wait;
    }
    return Res::Done;
}

Res ButtonsOnHost() {
    return Buttons("on the host's row", false, false, false) ? Res::Done : Res::Wait;
}

Res OwnRowGiven() {
    const std::wstring own = Dev::OwnRightsLine();
    if (!Holds(own, Phrase("kick")) || !Holds(own, Phrase("cremate"))) {
        FinishF(RV::Outcome::Fail, "the guest's own row reads '%ls' and does not say what was given", own.c_str());
        return Res::Wait;
    }
    ShotNow(L"pause-players-rights-own.png");
    return Res::Done;
}

Res PressBring() { return Press(Dev::BandButton(kBandTphere), "Bring them here"); }
Res PressCremate() { return Press(Dev::BandButton(kBandCremate), "the crematorium's button"); }
Res PressKick() { return Press(Dev::BandButton(kBandKick), "Kick"); }

Res Armed() {
    if (Dev::BandLabel(kBandCremate) != Wide(l10n::T(kConfirmCremate))) {
        Fail("the first press of the crematorium's button did not ask to confirm");
        return Res::Wait;
    }
    return Res::Done;
}

// The second guest's row once he is back: a new seating of the same slot.
Res OtherBack() { return RowOfSlot(kOtherSlot) ? Res::Done : Res::Wait; }

Res PrintTold() {
    if (Has("print")) return Res::Wait;
    if (RT::DevLastSaid().find(Said(l10n::T(kMayNoLonger), Phrase("print"))) == std::string::npos) {
        Fail("the printer was taken and the guest was not told");
        return Res::Wait;
    }
    return Res::Done;
}

Res OwnRowTaken() {
    if (!Holds(Dev::OwnRightsLine(), Said(l10n::T(kDoesNotLetYou), Phrase("print")))) {
        FinishF(RV::Outcome::Fail, "the guest's own row reads '%ls' and does not say what was taken",
                Dev::OwnRightsLine().c_str());
        return Res::Wait;
    }
    return Res::Done;
}

bool AllRun() { return Has("kick") && Has("ban") && Has("mute") && Has("cremate") && Has("bring"); }
bool NoneRun() { return !Has("kick") && !Has("ban") && !Has("mute") && !Has("cremate") && !Has("bring"); }

Res RunHeld() { return AllRun() ? Res::Done : Res::Wait; }

Res TakenBackTold() {
    if (!NoneRun()) return Res::Wait;
    const std::string said = RT::DevLastSaid();
    if (Has("print") || said.find(Before(l10n::T(kMayNoLonger))) == std::string::npos) {
        Fail("the rights were taken back and the guest was not told, or the printer's no did not stay");
        return Res::Wait;
    }
    return Res::Done;
}

// ---- leaving and coming back ----------------------------------------------------------------------------------------

Res Leave() {
    g_said0 = RT::DevSaidCount();
    g_joined0 = g_joined;
    g_dialed = false;
    if (!ue_wrap::engine::ReturnToMainMenu()) {
        Invalid("the return to the main menu could not be asked");
        return Res::Wait;
    }
    return Res::Done;
}

// Dials the host once from the menu, as rehost_rejoin does, and waits for the second `joined`.
Res Rejoin() {
    if (g_joined > g_joined0) return Res::Done;
    namespace WI = ue_wrap::world_identity;
    // The old session still runs until the reaper ends it after the return to the menu.
    const coop::net::Session* const session = coop::npc_sync::GetSession();
    if (g_dialed || (session && session->running())) return Res::Wait;
    if (WI::CurrentWorldKind() != WI::WorldKind::Other || coop::join_progress::Active()) return Res::Wait;
    const std::string addr = coop::config::ResolveString(::coop::config_registry::rows::net_peer) + ":" +
                             std::to_string(coop::config::ResolveInt(::coop::config_registry::rows::net_port));
    g_dialed = coop::session_manager::ConnectDirect(addr);
    if (g_dialed) UE_LOGI("pause_players_drill: rights: dialing the host again");
    return Res::Wait;
}

// One line at the join holds both what the guest may, beyond nothing, and what was taken from him.
Res ReturnedTold() {
    if (RT::DevSaidCount() == g_said0 || !AllRun()) return Res::Wait;
    const std::string said = RT::DevLastSaid();
    const std::string given = Before(l10n::T(kMay));
    const std::string taken = Said(l10n::T(kMayNot), Phrase("print"));
    if (RT::DevSaidCount() != g_said0 + 1 || said.find(given) == std::string::npos ||
        said.find(taken) == std::string::npos) {
        FinishF(RV::Outcome::Fail, "at the return %u line(s) were said, the last one '%s'", RT::DevSaidCount() - g_said0,
                ue_wrap::log::Text(said).c_str());
        return Res::Wait;
    }
    return Res::Done;
}

Res LeftForGood() {
    EndQuiet("the helper left for good; the host says the verdict");
    return Res::Wait;
}

// ---- the second guest -----------------------------------------------------------------------------------------------

Res OtherStart() {
    g_orders0 = coop::teleport_client::HostOrdersApplied();
    const std::wstring nick = coop::roster_ledger::DisplayName(kHelperSlot);
    if (nick.empty()) return Res::Wait;
    g_helperNick = coop::text::ToUtf8(nick);
    return Res::Done;
}

// The order arrived and this body stands beside the helper's puppet.
Res Brought() {
    if (coop::teleport_client::HostOrdersApplied() <= g_orders0) return Res::Wait;
    auto& registry = coop::players::Registry::Get();
    coop::RemotePlayer* const helper = registry.Puppet(static_cast<uint8_t>(kHelperSlot));
    void* const me = registry.Local();
    ue_wrap::FVector a{}, b{};
    if (!me || !helper || !ue_wrap::engine::TryGetActorLocation(me, a) || !helper->TryGetLocation(b)) return Res::Wait;
    const float dx = a.X - b.X, dy = a.Y - b.Y, dz = a.Z - b.Z;
    if (dx * dx + dy * dy + dz * dz > kBroughtWithinCm * kBroughtWithinCm) return Res::Wait;  // the bound says INVALID
    return Res::Done;
}

// The end's window of a guest thrown out: Arg() is "burn" or "kick". Read, closed, and the drill goes on to dial again.
Res ThrownOut() {
    if (!ND::IsShown() || !ND::IsOpen("end_reason")) return Res::Wait;
    const bool kick = std::string_view(Arg()) == "kick";
    char by[192];
    if (l10n::Fmt(by, sizeof(by), l10n::T(kByWords), g_helperNick.c_str()) < 0) {
        Invalid("the maker's words did not format");
        return Res::Wait;
    }
    std::string all;
    bool sentence = false, maker = false;
    for (const std::string& line : ND::BodyTexts()) {
        all += " | " + line;
        sentence = sentence || (kick && line == l10n::T(kKickedWords));
        maker = maker || line == by;
    }
    UE_LOGI("pause_players_drill: rights: the end notice reads%s", ue_wrap::log::Text(all).c_str());
    if ((kick && !sentence) || !maker) {
        FinishF(RV::Outcome::Fail, "the end notice after a friend's %s does not say it and who did it:%s", Arg(),
                ue_wrap::log::Text(all).c_str());
        return Res::Wait;
    }
    g_joined0 = g_joined;
    g_dialed = false;
    coop::join_progress::ClearNotice();
    return Res::Done;
}

// The bits this guest holds, and the same with the kick's set, written as the host would write them.
uint32_t g_bits = 0;

Res Forge() {
    g_bits = HeldBits();
    const R::Line* const kick = R::Find("kick");
    LG::SetBits(LG::AppliedSerial(), g_bits | R::BitOf(*kick));
    return Res::Done;
}

// The press of the forged Kick cleared the reply line, so a line there is the host's answer to it.
Res Refused() {
    char want[256];
    if (l10n::Fmt(want, sizeof(want), l10n::T(coop::commands::kNotGiven.data()), Phrase("kick").c_str()) < 0) {
        Invalid("the refusal's words did not format");
        return Res::Wait;
    }
    if (!coop::roster_ledger::Get(kHelperSlot).occupied()) {
        Fail("the forged Kick took effect: the player it named left the game");
        return Res::Wait;
    }
    const std::wstring reply = Dev::ReplyLine();
    if (reply.empty()) return Res::Wait;  // no answer yet: the bound says INVALID
    if (!Holds(reply, want)) {
        FinishF(RV::Outcome::Fail, "the forged Kick was answered '%ls', not refused", reply.c_str());
        return Res::Wait;
    }
    LG::SetBits(LG::AppliedSerial(), g_bits);
    return Res::Done;
}

Res OtherEnd() {
    EndQuiet("the second guest's steps are done; the host says the verdict");
    return Res::Wait;
}

#define PPR_SAY(line) {"its line to be said", &Say, kBoundMs, line, true}
#define PPR_WAIT(line) {"the other peer's line", &WaitSeen, kPeerBoundMs, line, true}
#define PPR_TOLD(token) {"the told line of " token, &Told, kBoundMs, token}
#define PPR_PICK(slot) {"a card to take a press", &Pick, kBoundMs, slot}
#define PPR_REOPEN {"the player's Escape event", &Escape, kBoundMs, nullptr, true},                              \
                   {"the pause menu to open with the Players button injected", &WaitMenu, kBoundMs, nullptr, true}, \
                   PP_OPENPAGE

const Step kHelper[] = {
    PP_PRE,
    {"the red to be armed", &HelperArm, kBoundMs},
    PP_OPENPAGE,
    PPR_WAIT(kCleared),
    {"the second guest's card to take a press", &Pick, kPeerBoundMs, "2"},
    {"no button and no word of a right", &HelperClean, kBoundMs},
    PPR_SAY(kHelperClean),
    PPR_WAIT(kKickGiven),
    PPR_TOLD("kick"),
    PPR_SAY(kKickTold),
    PPR_WAIT(kBringGiven),
    PPR_TOLD("bring"),
    PPR_SAY(kBringTold),
    PPR_WAIT(kCremateGiven),
    PPR_TOLD("cremate"),
    PPR_SAY(kCremateTold),
    PPR_PICK("2"),
    {"the three buttons on a guest's row", &ButtonsOnOther, kBoundMs},
    PPR_PICK("0"),
    {"no such button on the host's row", &ButtonsOnHost, kBoundMs},
    PPR_PICK("1"),
    {"the own row's words", &OwnRowGiven, kBoundMs},
    PPR_PICK("2"),
    {"Bring them here to take a press", &PressBring, kBoundMs},
    PPR_SAY(kBringSent),
    PPR_WAIT(kBroughtOk),
    {"the crematorium's button to take a press", &PressCremate, kBoundMs},
    {"the button to ask to confirm", &Armed, kBoundMs},
    {"the crematorium's button to take a second press", &PressCremate, kBoundMs},
    PPR_WAIT(kBurned),
    {"the second guest's row again", &OtherBack, kPeerBoundMs},
    PPR_PICK("2"),
    {"Kick to take a press", &PressKick, kBoundMs},
    PPR_WAIT(kKicked),
    PPR_WAIT(kPrintTaken),
    {"the told line of the printer", &PrintTold, kBoundMs},
    PPR_PICK("1"),
    {"the own row's words of what was taken", &OwnRowTaken, kBoundMs},
    PPR_SAY(kPrintTold),
    PPR_WAIT(kRunGiven),
    {"the five rights to arrive", &RunHeld, kBoundMs},
    PPR_SAY(kRunTold),
    PPR_WAIT(kLeave),
    {"the leave to be asked", &Leave, kBoundMs, nullptr, true},
    {"the second join", &Rejoin, kPeerBoundMs, nullptr, true},
    {"the told line at the return", &ReturnedTold, kBoundMs, nullptr, true},
    PPR_SAY(kReturned),
    PPR_WAIT(kTakenBack),
    {"the told line of what was taken back", &TakenBackTold, kBoundMs, nullptr, true},
    PPR_SAY(kBackTold),
    PPR_WAIT(kGo),
    {"the leave to be asked", &Leave, kBoundMs, nullptr, true},
    {"the end", &LeftForGood, kBoundMs, nullptr, true},
};

const Step kOther[] = {
    {"the world, its player, the pause menu and the page's watches", &Ready, kReadyBoundMs},
    {"the helper's name", &OtherStart, kPeerBoundMs, nullptr, true},
    PPR_SAY(kOtherIn),
    PPR_WAIT(kBringSent),
    {"the host's teleport order to put this body beside the helper", &Brought, kBoundMs, nullptr, true},
    PPR_SAY(kBroughtOk),
    {"the end notice of the crematorium", &ThrownOut, kPeerBoundMs, "burn", true},
    {"the second join", &Rejoin, kPeerBoundMs, nullptr, true},
    PPR_SAY(kBurned),
    {"the end notice of the kick", &ThrownOut, kPeerBoundMs, "kick", true},
    {"the third join", &Rejoin, kPeerBoundMs, nullptr, true},
    PPR_SAY(kKicked),
    PPR_WAIT(kForge),
    PPR_REOPEN,
    {"the bits to be forged", &Forge, kBoundMs},
    PPR_PICK("1"),
    {"the forged Kick to take a press", &PressKick, kBoundMs},
    {"the host's refusal", &Refused, kBoundMs},
    PPR_SAY(kForgeRefused),
    {"the end", &OtherEnd, kBoundMs, nullptr, true},
};

#undef PPR_SAY
#undef PPR_WAIT
#undef PPR_TOLD
#undef PPR_PICK
#undef PPR_REOPEN

}  // namespace

Script RightsGuestScript(int slot) {
    if (slot == kHelperSlot) return {kHelper, sizeof(kHelper) / sizeof(kHelper[0])};
    if (slot == kOtherSlot) return {kOther, sizeof(kOther) / sizeof(kOther[0])};
    return {};
}

}  // namespace coop::dev::pause_players_drill::detail
