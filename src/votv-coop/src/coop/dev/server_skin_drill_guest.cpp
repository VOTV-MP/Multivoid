// coop/dev/server_skin_drill_guest.cpp -- the server skin drill's guest (coop/dev/server_skin_drill.h): it runs the host's
// commands, presses the custom-content window and the Players page with posted clicks (the row drill_cursor), and reads
// the mesh on its copy of the host.

// The words a denial is told in. Ahead of everything that brings windows.h in, whose max macro breaks this header.
#include "../content_fetch/fetch_table.h"

#include "own_skin_drill_detail.h"  // the body checks
#include "server_skin_drill_detail.h"
#include "drill_creature_stage.h"       // the guest's readiness, frames waited (src-local)
#include "drill_turns.h"                // the two-peer turns (src-local)
#include "mod_settings_drill_detail.h"  // the player's Escape and the game's resume (src-local)

#include "harness/session_runtime.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/offer.h"
#include "coop/content_policy/offer_prompt.h"
#include "coop/content_policy/policy.h"
#include "coop/content_policy/server_memory.h"
#include "coop/dev/posted_click.h"
#include "coop/player/file_skin_source.h"
#include "coop/player/local_body.h"
#include "coop/player/players_registry.h"
#include "coop/player/remote_player.h"
#include "coop/player/skin_registry.h"
#include "coop/player/skin_shown.h"
#include "coop/server_skins/server_skins.h"
#include "coop/session/player_handshake.h"
#include "ue_wrap/core/log.h"
#include "ui/native_dialog.h"
#include "ui/pause_menu_state.h"
#include "ui/pause_players/pause_players_dev.h"

#include <cstdlib>
#include <functional>

namespace coop::dev::server_skin_drill {
namespace {

namespace CF  = coop::config;
namespace CFe = coop::content_fetch;
namespace CP  = coop::content_policy;
namespace CR  = coop::config_registry;
namespace FS  = coop::file_skins;
namespace ND  = ui::native_dialog;
namespace OF  = coop::content_policy::offer;
namespace OP  = coop::content_policy::offer_prompt;
namespace OS  = coop::dev::own_skin_drill;
namespace PC  = coop::dev::posted_click;
namespace PD  = ui::pause_players::dev;
namespace PM  = coop::dev::mod_settings_drill::detail::pause;
namespace SH  = coop::skin_shown;
namespace SM  = coop::content_policy::server_memory;
namespace SS  = coop::server_skins;
namespace ST  = coop::dev::drill_stage;
namespace TU  = coop::dev::drill_turns;

constexpr size_t kAt = static_cast<size_t>(CP::Kind::Skins);
constexpr uint8_t kKind = static_cast<uint8_t>(CP::Kind::Skins);

int g_made = 0, g_failed = 0;  // game thread: what the server's skin moved to, counted
uint32_t g_lines = 0;          // the lines of new content said as the first yes ended

void OnServerSkin(FS::ServerChange change) {
    if (change == FS::ServerChange::Made) ++g_made;
    if (change == FS::ServerChange::Failed) ++g_failed;
}

bool Ok(const std::string& answer) { return answer == "ok"; }

// "FAIL ..." once the file of the standing row was refused here, else empty. Game thread.
std::string RowRefused() {
    CFe::Id id{};
    bool held = false;
    return SS::dev::GuestRow(id, held) && CFe::Refused(kKind, id) ? "FAIL the guest refused the host's file: " + SS::dev::RefusedRule()
                                                                  : std::string();
}

// ---- reads of the copy of the host ----

void* HostPuppet() {
    coop::RemotePlayer* const rp = coop::players::Registry::Get().Puppet(0);
    return rp && rp->valid() ? rp->GetActor() : nullptr;
}

// "FAIL ..." while the copy wears the skin file `name`, else empty. Game thread.
std::string Wearing(const std::string& name, const char* when) {
    void* const body = HostPuppet();
    return body && OS::WearsFile(body, name) ? std::string("FAIL the guest's copy of the host wears the file ") + when : "";
}

// The copy wears the skin file `name`, or the shipped skin `name`, as the step ends.
std::string Judge(const std::string& name, bool file, const char* when) {
    bool stands = false, wears = false;
    std::string on;
    TU::OnGT([&] {
        void* const body = HostPuppet();
        stands = body != nullptr;
        wears = stands && (file ? OS::WearsFile(body, name) : OS::WearsShipped(body, name));
        if (stands) on = OS::MeshOn(body);
    });
    if (!stands) return "INVALID the guest has no copy of the host";
    return wears ? "ok" : "FAIL the guest's copy of the host wears " + on + " " + when;
}

// ---- waits ----

// `done` on the game thread until it holds; `bad` ends the wait at once with what it answers.
std::string Until(const char* what, int seconds, const std::function<bool()>& done,
                  const std::function<std::string()>& bad = [] { return std::string(); }) {
    std::string why;
    const bool met = TU::Poll(what, seconds, [&] {
        why = bad();
        return !why.empty() || done();
    });
    if (!why.empty()) return why;
    return met ? "ok" : std::string("INVALID never came: ") + what;
}

// `n` more runs of the shown skins' converge, which puts on a body what was decided for it.
std::string Converged(uint32_t n, const std::function<std::string()>& bad = [] { return std::string(); }) {
    uint32_t from = 0;
    TU::OnGT([&] { from = SH::Converges(); });
    return Until("the shown skins' converge", 60, [&] { return SH::Converges() >= from + n; }, bad);
}

// ---- presses ----

// A posted press and release on what `target` answers, one step a presented frame.
std::string Press(const std::function<void*()>& target, const char* what) {
    PC::Aim aim;
    bool down = false;
    for (int i = 0; i < 900; ++i) {  // the bound only says INVALID
        bool done = false;
        const char* why = nullptr;
        TU::OnGT([&] {
            void* const w = target();
            if (!w) return;
            if (!down) {
                const PC::Aimed aimed = PC::AimAtWidget(aim, w);
                if (aimed == PC::Aimed::NoWindow) why = "the game window was not found";
                else if (aimed == PC::Aimed::Covered) why = PC::kCoveredText;
                else if (aimed == PC::Aimed::On) down = PC::PostDown(aim, w) == PC::Pressed::Sent;
                return;
            }
            const PC::Landing landing = PC::AwaitPress(aim, w, what);
            if (landing == PC::Landing::Lost) down = false;
            else if (landing == PC::Landing::GaveUp) why = PC::kNeverPressedText;
            else if (landing == PC::Landing::Landed) done = PC::PostUp(aim);
        });
        if (why) return std::string("INVALID ") + what + ": " + why;
        if (done) return "ok";
        if (!ST::Frames(1)) return "INVALID no frames were presented";
    }
    return std::string("INVALID ") + what + " could not be pressed";
}

// A press on a button of the window that is up, once the window takes clicks: one made as it appears is ignored by design.
// The window is gone when it has answered.
std::string PressAnswer(ND::Role role, const char* what) {
    void* button = nullptr;
    std::string r = Until("the window taking clicks", 60, [&] {
        button = ND::TakesClicks() ? ND::ButtonWidget(role) : nullptr;
        return button != nullptr;
    });
    if (Ok(r)) r = Press([role] { return ND::ButtonWidget(role); }, what);
    if (Ok(r)) r = Until("the window's end after the press", 20, [&] { return ND::ButtonWidget(role) != button; });
    return r;
}

std::string PressDownload() { return PressAnswer(ND::Role::Confirm, "the window's Download"); }

// The window lists the one skin the host gives out.
std::string ListsOne(const OP::Snapshot& snap) {
    const uint32_t count = snap.present[kAt] ? snap.entry[kAt].listing.count : 0;
    return count == 1 ? std::string("ok") : TU::Text("FAIL the window lists %u player skin(s), and the host gives out 1", count);
}

// The window of the join: the connection's one chance, which lists the host's skin or has none to give.
std::string JoinWindow(const std::function<std::string()>& bad = [] { return std::string(); }) {
    OP::Snapshot snap;
    const std::string up = Until(
        "the join's window", 600, [&] { return ND::IsShown() && OP::Read(snap); },
        [&] {
            const OF::Counts c = OF::ReadCounts();
            if (c.chanceSpent && c.armed == 0) return std::string("FAIL the join brought no window for the host's skin");
            return bad();
        });
    return Ok(up) ? ListsOne(snap) : up;
}

// A yes on the window that is up, and the host's skin built: judged at the converge after that.
std::string YesAndWear(const std::string& name) {
    int made = 0, failed = 0;
    TU::OnGT([&] {
        made = g_made;
        failed = g_failed;
    });
    std::string r = PressDownload();
    if (!Ok(r)) return r;
    r = Until("the host's skin built", 120, [&] { return g_made > made; },
              [&] { return g_failed > failed ? std::string("FAIL the host's skin could not be had here") : std::string(); });
    if (Ok(r)) r = Converged(1);
    return Ok(r) ? Judge(name, true, "after the yes") : r;
}

// ---- the commands ----

// Once a process: the settings the arm needs, and the server's skin heard.
std::string Stage() {
    static bool staged = false;
    if (staged) return "ok";
    const Arm arm = ArmNow();
    const bool all = arm == Arm::Adult || arm == Arm::Private;
    std::string r = "ok";
    TU::OnGT([&] {
        std::string keep;
        if (CP::CurrentMode() != (all ? CP::Mode::All : CP::Mode::Ask)) {
            r = all ? "INVALID the arm needs content.custom=all on the guest" : "INVALID the arm needs content.custom=ask on the guest";
        } else if (CF::ResolveFailClosed(CR::rows::content_keep, keep) != CF::FailClosedRead::Value || keep != "off") {
            r = "INVALID the arm needs content.keep=off on the guest: a file kept from an earlier run is not downloaded";
        } else if (!all && SM::Remembered(CP::HostKey(), CP::Kind::Skins) != SM::Answer::Unasked) {
            CP::ForgetRemembered();
            r = "INVALID this host was already answered on this PC -- forgotten now, run again";
        } else {
            FS::SubscribeServer(&OnServerSkin);
        }
    });
    staged = Ok(r);
    return r;
}

std::string Window(const std::string& a) {
    std::string r = JoinWindow();
    if (Ok(r)) r = YesAndWear(a);
    TU::OnGT([] { g_lines = OF::ReadCounts().lines; });
    return r;
}

// The name a record that names the file goes by here: the server's form of the file's own name.
std::string Served(const std::string& file) { return "host-" + file.substr(file.find('-') + 1); }

// A second file named in play: a line, no window, nothing asked, and the backup on the copy.
std::string Line(const std::string& b) {
    uint32_t asked = 0;
    TU::OnGT([&] { asked = CFe::CountsOf(kKind).asked; });
    const auto bad = [&] {
        if (OP::IsOpen()) return std::string("FAIL a window opened in play");
        if (CFe::CountsOf(kKind).asked != asked) return std::string("FAIL a file was asked for without a yes");
        return Wearing(b, "that was never said yes to");
    };
    std::string r = Until("the second file's record and line", 120,
                          [&] { return SH::Of(0).worn == Served(b) && OF::ReadCounts().lines > g_lines; }, bad);
    if (Ok(r)) r = Converged(2, bad);
    return Ok(r) ? Judge(OS::kBackup, false, "before the second yes") : r;
}

// The Players page's Custom content button, and a yes on the window it shows.
std::string Again(const std::string& b) {
    bool sent = false;
    std::string r = Until("the Players page's watches", 60, [] { return PD::WatchesLive(); });
    if (!Ok(r)) return r;
    TU::OnGT([&] { sent = PM::SendEscape(); });
    if (!sent) return "INVALID the Escape event was not found on the local player";
    r = Until("the pause menu", 60, [] { return ui::pause_menu_state::IsPauseMenuOpen() && PD::PlayersButton(); });
    if (Ok(r)) r = Press([] { return PD::PlayersButton(); }, "the Players button");
    if (Ok(r)) r = Until("the Players page", 60, [] { return PD::PageShownNow() && PD::ContentButton(); });
    if (Ok(r)) r = Press([] { return PD::ContentButton(); }, "the Custom content button");
    if (!Ok(r)) return r;
    OP::Snapshot snap;
    r = Until("the window of the Custom content button", 60,
              [&] { return ND::IsShown() && OP::Read(snap) && snap.reopened; });
    if (Ok(r)) r = ListsOne(snap);
    if (Ok(r)) r = YesAndWear(b);
    TU::OnGT([] { PM::Resume(); });
    return r;
}

std::string Shipped(const std::string& skin) {
    CFe::Id id{};
    bool held = false;
    std::string r = Until("the record and the row's end", 120,
                          [&] { return SH::Of(0).worn == skin && !SS::dev::GuestRow(id, held); });
    if (Ok(r)) r = Converged(1);
    return Ok(r) ? Judge(skin, false, "after the file was taken off") : r;
}

// The guest's own body wears its own copy of the file.
std::string Own(const std::string& a) {
    return Until("this player's own body in the file", 300,
                 [&] {
                     void* const me = OS::MyBody();
                     return me && OS::WearsFile(me, a);
                 },
                 [&] {
                     return FS::Ask(a).state == FS::Wearable::No ? std::string("FAIL the guest cannot wear its own file")
                                                                 : std::string();
                 });
}

std::string No(const std::string& a) {
    const auto bad = [&] { return Wearing(a, "that the guest said no to"); };
    std::string r = JoinWindow(bad);
    if (!Ok(r)) return r;
    r = PressAnswer(ND::Role::Back, "the window's Not now");
    if (Ok(r)) r = Until("the answer No", 60, [] { return CP::AnswerInForce(CP::Kind::Skins) == SM::Answer::No; }, bad);
    if (Ok(r)) r = Converged(2, bad);
    if (Ok(r)) r = Until("nothing left to fetch", 60, [] { return CFe::Quiet(); }, bad);
    if (!Ok(r)) return r;
    uint32_t asked = 0;
    TU::OnGT([&] { asked = CFe::CountsOf(kKind).asked; });
    if (asked != 0) return TU::Text("FAIL %u file(s) were asked for after a No", asked);
    return Judge(OS::kBackup, false, "after a No");
}

// The guest's folder holds the file and it is ready to be worn, as a player who has it would.
std::string Folder(const std::string& a) {
    TU::OnGT([] { FS::Refresh(); });
    std::string r = Until("the guest's skin folder", 180, [] { return OS::AllRead(); });
    if (!Ok(r)) return r;
    return Until("the guest's own copy made", 300, [&] { return FS::Ask(a).state == FS::Wearable::Yes; },
                 [&] {
                     return FS::Ask(a).state == FS::Wearable::No ? std::string("FAIL the guest cannot wear its own file")
                                                                 : std::string();
                 });
}

// A yes while the host holds the file back: the ask is out, and the copy wears the backup.
std::string Held(const std::string& a) {
    const auto bad = [&] { return Wearing(a, "while the host holds it back"); };
    std::string r = JoinWindow(bad);
    if (Ok(r)) r = PressDownload();
    if (Ok(r)) r = Until("the ask", 120, [] { return CFe::CountsOf(kKind).asked >= 1; }, bad);
    if (Ok(r)) r = Converged(2, bad);
    return Ok(r) ? Judge(OS::kBackup, false, "while the host holds its file back") : r;
}

std::string Released(const std::string& a) {
    CFe::Id id{};
    bool held = false;
    std::string r = Until("the host's file", 600, [&] { return SS::dev::GuestRow(id, held) && held; }, &RowRefused);
    if (Ok(r)) r = Converged(1);
    return Ok(r) ? Judge(a, true, "after the host sent its file") : r;
}

// No row and nothing to see of an adult file: the record says it is the host's own.
std::string Backup(const std::string& a) {
    const auto bad = [&] { return Wearing(a, "that is an adult one"); };
    std::string r = Until("the host's record", 180, [] { return SH::Of(0).record.tag == coop::net::kSkinTagOwn; }, bad);
    if (Ok(r)) r = Converged(2, bad);
    if (!Ok(r)) return r;
    CFe::Id id{};
    bool held = false, row = false;
    TU::OnGT([&] { row = SS::dev::GuestRow(id, held); });
    if (row) return "FAIL a row of the server stands for an adult file";
    return Judge(OS::kBackup, false, "for a host that wears an adult file");
}

std::string Adult(const std::string& a) {
    CFe::Id id{};
    bool held = false;
    const auto bad = [&] {
        if (SS::dev::GuestRow(id, held) && held) return std::string("FAIL the guest took a file that says it is an adult one");
        return Wearing(a, "that is an adult one");
    };
    std::string r = Until("the landing's answer", 600,
                          [&] { return SS::dev::GuestRow(id, held) && !held && CFe::Refused(kKind, id); }, bad);
    if (!Ok(r)) return r;
    std::string rule;
    TU::OnGT([&] { rule = SS::dev::RefusedAsAdult() ? std::string() : SS::dev::RefusedRule(); });
    if (!rule.empty()) return "FAIL the adult file was refused for another reason: " + rule;
    r = Converged(2, bad);
    return Ok(r) ? Judge(OS::kBackup, false, "after the refusal") : r;
}

std::string HeldFile(const std::string& a) {
    CFe::Id id{};
    bool held = false;
    return Until("the worn file", 600,
                 [&] { return SS::dev::GuestRow(id, held) && held && coop::skins::FileSkinName(id) == a; }, &RowRefused);
}

CFe::Id IdOfHex(const std::string& hex) {
    CFe::Id id{};
    for (size_t i = 0; i < id.size() && 2 * i + 1 < hex.size(); ++i)
        id[i] = static_cast<uint8_t>(std::strtoul(hex.substr(2 * i, 2).c_str(), nullptr, 16));
    return id;
}

// An ask for a file of the host's folder that nobody wears.
std::string Want(const std::string& hex, uint32_t bytes) {
    const CFe::Id id = IdOfHex(hex);
    uint32_t landed = 0;
    TU::OnGT([&] {
        landed = CFe::CountsOf(kKind).landed;
        CFe::Need(kKind, id, bytes);
    });
    return Until("the answer to the ask", 300,
                 [] { return SS::dev::DeniedRule() == CFe::rule::kNeverAnnounced; },
                 [&] {
                     if (CFe::CountsOf(kKind).landed > landed) return std::string("FAIL the host sent a file nobody wears");
                     const std::string rule = SS::dev::DeniedRule();
                     return rule.empty() || rule == CFe::rule::kNeverAnnounced ? std::string()
                                                                               : "FAIL the ask was denied as: " + rule;
                 });
}

// A record that names a server skin, sent by a guest.
std::string Forge(const std::string& hex) {
    const CFe::Id id = IdOfHex(hex);
    TU::OnGT([&] {
        const coop::net::SkinRecord forged{coop::local_body::LocalSkinRecord().backup, coop::net::kSkinTagServer,
                                           std::string(reinterpret_cast<const char*>(id.data()), id.size())};
        coop::player_handshake::AnnounceLocalSkin(harness::session_runtime::Session(), forged);
    });
    return "ok";
}

std::string Run(int, const std::string& command) {
    const size_t space = command.find(' ');
    const std::string verb = command.substr(0, space);
    const std::string rest = space == std::string::npos ? std::string() : command.substr(space + 1);
    if (verb == "restore") {
        Restore();
        return "ok";
    }
    if (verb == "rejoin") return "ok";
    std::string r = Stage();
    if (!Ok(r)) return r;
    if (verb == "window") r = Window(rest);
    else if (verb == "line") r = Line(rest);
    else if (verb == "again") r = Again(rest);
    else if (verb == "shipped") r = Shipped(rest);
    else if (verb == "own") r = Own(rest);
    else if (verb == "no") r = No(rest);
    else if (verb == "folder") r = Folder(rest);
    else if (verb == "held") r = Held(rest);
    else if (verb == "released") r = Released(rest);
    else if (verb == "backup") r = Backup(rest);
    else if (verb == "adult") r = Adult(rest);
    else if (verb == "held-file") r = HeldFile(rest);
    else if (verb == "want") {
        const size_t cut = rest.find(' ');
        r = Want(rest.substr(0, cut),
                 cut == std::string::npos ? 0 : static_cast<uint32_t>(std::strtoul(rest.c_str() + cut + 1, nullptr, 10)));
    } else if (verb == "forge") {
        r = Forge(rest);
    } else {
        r = "INVALID unknown command";
    }
    return r;
}

void SayReady() { UE_LOGI("server_skin: the guest is ready to rejoin"); }

}  // namespace

void RunGuest() { TU::RunGuest(&ST::GuestReady, "rejoin", &SayReady, &Run); }

}  // namespace coop::dev::server_skin_drill
