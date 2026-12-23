// coop/dev/content_button_drill.cpp -- see coop/dev/content_button_drill.h. The host's picture on offer is made with the picture
// drill's fixtures, frame spawn and pick; the pages and the dialog are pressed with posted clicks and keys.

#include "coop/dev/content_button_drill.h"

#include "picture_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/content_policy/host_offer.h"
#include "coop/content_policy/offer.h"
#include "coop/content_policy/policy.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/game_window.h"
#include "coop/dev/posted_click.h"
#include "coop/dev/rig_asset_folder.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "mod_settings_drill_detail.h"   // pause::SendEscape
#include "ue_wrap/core/cached_obj_ref.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/umg_build.h"
#include "ui/mod_settings/mod_settings_calls.h"
#include "ui/native_dialog.h"
#include "ui/native_keys.h"
#include "ui/native_pointer.h"
#include "ui/native_screen_footer.h"
#include "ui/pause_menu_state.h"
#include "ui/pause_players/pause_players_dev.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>

namespace coop::dev::content_button_drill {
namespace {

namespace CF = coop::config;
namespace CP = coop::content_policy;
namespace CR = ::coop::config_registry;
namespace DC = coop::dev::drill_chat;
namespace E  = ue_wrap::engine;
namespace FX = coop::dev::picture_drill::detail::fixture;
namespace GT = ue_wrap::game_thread;
namespace GW = coop::dev::game_window;
namespace ND = ui::native_dialog;
namespace NK = ui::native_keys;
namespace NS = ui::native_screen;
namespace PC = coop::dev::posted_click;
namespace PD = ui::pause_players::dev;
namespace PIC = coop::dev::picture_drill::detail;
namespace PS = coop::dev::mod_settings_drill::detail::pause;
namespace RV = coop::rig_verdict;

constexpr const char* kTag = "content-button";
constexpr const char* kDialog = "content_offer";   // the offer window's dialog tag
// The lines the two peers sequence themselves on.
constexpr const char* kGuestHeld = "[CNT] guest held";
constexpr const char* kFailed = "[CNT] failed";
// The offer window's left button, first as it opens and then as the Players page opens it again (its msgids).
constexpr const char* kNotNow = "Not now";
constexpr const char* kBack = "Back";
// The list the host's picture stands in: a frame of size 0 reads the H list.
constexpr auto kList = ue_wrap::main_gamemode_pictures::List::PicsH;
// Time bounds, each INVALID: a step of this peer's own screen, and one that waits on the other player.
constexpr uint64_t kStepBoundMs = 60000;
constexpr uint64_t kPeerBoundMs = 300000;
// Game ticks an effect may take to reach the screen once its cause has happened: after them it never will.
constexpr int kFollowTicks = 30;

enum class Step {
    Ready, HostFixtureWatch, HostImport, HostPieceNamed, HostOffer, HostWaitHeld,
    GuestOffer, GuestNotNow, GuestAnswered, PressContent, Reopened, PostEscape, Closed,
    Escape, Menu, PressPlayers, Page,   // both peers' walk to the Players page
    Done
};
enum Role { kNone, kHost, kClient };

std::atomic<int> g_role{kNone};
Step             g_step = Step::Ready;
uint64_t         g_stepMs = 0;
int              g_ticks = 0;        // ticks an effect has been waited for in this step
PC::Aim          g_aim;
int              g_phase = 0;        // a press's own phases
ue_wrap::CachedObjRef g_piece;       // the host's painted frame
uint32_t         g_posts = 0;        // the POSTs of importAssets before the call
uint32_t         g_keysBefore = 0;   // the posted Escape: the window's count before it, then the drain it was seen at
bool             g_keySeen = false;
uint64_t         g_seenSerial = 0;

const std::string& Mode() {
    static const std::string s = CF::ResolveEnum(CR::rows::content_button_drill);
    return s;
}

bool Armed() { return Mode() != "off"; }
bool IsHost() { return g_role.load(std::memory_order_acquire) == kHost; }
const char* RoleName() { return IsHost() ? "host" : "client"; }

void Go(Step s) {
    g_step = s;
    g_stepMs = ::GetTickCount64();
    g_ticks = 0;
    g_phase = 0;
    PC::Forget(g_aim);
}

// The host's frame goes first, then its picture files, so no piece names a file that is gone.
void TakeBack() {
    if (!IsHost()) return;
    if (void* const a = g_piece.Get()) E::DestroyActor(a);
    g_piece.Reset();
    FX::End();
}

void Finish(RV::Outcome o, const char* fmt, ...) {
    if (g_step == Step::Done) return;
    char what[360];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    TakeBack();
    ui::native_pointer::Release();
    RV::Say(kTag, o, "%s: %s", RoleName(), what);
    if (!IsHost() && o != RV::Outcome::Pass) DC::Say(kFailed);
    Go(Step::Done);
}

// ---- a posted press ------------------------------------------------------------------------------------------------

// True once the click the press made has been handled to its end; an unrecoverable press ends the run. `widget` may be gone once
// the button is up (a dialog's own button closes it).
bool Press(void* widget, const char* what) {
    if (!widget && g_phase < 3) return false;
    switch (g_phase) {
    case 0:
        switch (PC::AimAtWidget(g_aim, widget)) {
        case PC::Aimed::Wait: break;
        case PC::Aimed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); break;
        case PC::Aimed::Covered: Finish(RV::Outcome::Invalid, "%s: %s", what, PC::kCoveredText); break;
        case PC::Aimed::On: g_phase = 1; break;
        }
        return false;
    case 1:
        switch (PC::PostDown(g_aim, widget)) {
        case PC::Pressed::Sent: g_phase = 2; break;
        case PC::Pressed::Moved: g_phase = 0; break;
        case PC::Pressed::NoWindow: Finish(RV::Outcome::Invalid, "the game window was not found to post to"); break;
        }
        return false;
    case 2:
        switch (PC::AwaitPress(g_aim, widget, what)) {
        case PC::Landing::Wait: break;
        case PC::Landing::Lost: g_phase = 0; break;
        case PC::Landing::GaveUp: Finish(RV::Outcome::Invalid, "%s: %s", what, PC::kNeverPressedText); break;
        case PC::Landing::Landed:
            if (!PC::PostUp(g_aim)) Finish(RV::Outcome::Invalid, "the game window was not found to post to");
            else g_phase = 3;
            break;
        }
        return false;
    default:
        if (!PC::ClickHandled(g_aim)) return false;
        if (const char* lost = PC::LostClick(false)) {
            Finish(RV::Outcome::Invalid, "%s: %s", what, lost);
            return false;
        }
        return true;
    }
}

// The words on the left button of the dialog up now; empty when it has none or they cannot be read.
std::string LeftWord() {
    void* const button = ND::ButtonWidget(ND::Role::Back);
    void* const text = button ? ue_wrap::umg::ChildAt(button, 0) : nullptr;
    std::wstring w;
    if (!text || !ui::mod_settings::calls::GetText(text, L"TextBlock", L"GetText", w)) return {};
    return coop::text::ToUtf8(w);
}

// ---- the host's picture on offer -------------------------------------------------------------------------------------

void HostReady() {
    if (!coop::players::Registry::Get().Local() || !coop::host_world_settle::Settled() || !PD::WatchesLive()) return;
    std::string dir, why;
    if (!coop::dev::rig_asset_folder::Check(&dir, &why)) {
        Finish(RV::Outcome::Invalid, "the picture needs rig_asset_folder and new_game_rules=customContent=1: %s", why.c_str());
        return;
    }
    FX::ArmWatch();
    Go(Step::HostFixtureWatch);
}

void HostFixtures() {
    if (!FX::WatchReady()) return;
    std::string dir, why;
    if (!coop::dev::rig_asset_folder::Check(&dir, &why)) {
        Finish(RV::Outcome::Invalid, "the rig's asset folder: %s", why.c_str());
        return;
    }
    if (!FX::Write(coop::text::FromUtf8Lossy(dir.data(), dir.size()), {kList})) {
        Finish(RV::Outcome::Invalid, "the picture files could not be written");
        return;
    }
    g_posts = FX::Posts();
    if (!FX::Import()) Finish(RV::Outcome::Invalid, "the game's importAssets did not run");
    else Go(Step::HostImport);
}

void HostImport() {
    if (FX::Posts() == g_posts) return;
    if (!FX::Listed(kList, 0)) {
        Finish(RV::Outcome::Invalid, "the game's list does not hold the drill's picture after the import");
        return;
    }
    void* const me = coop::players::Registry::Get().Local();
    ue_wrap::FVector at{};
    if (!me || !E::TryGetActorLocation(me, at)) {
        Finish(RV::Outcome::Invalid, "the host's player could not be placed");
        return;
    }
    const ue_wrap::FVector fwd = E::GetActorForwardVector(me);
    const ue_wrap::FVector to{at.X + fwd.X * PIC::kSpawnAheadCm, at.Y + fwd.Y * PIC::kSpawnAheadCm, at.Z};
    void* const piece = PIC::SpawnPiece(PIC::FrameKind(0), to);
    if (!piece) {
        Finish(RV::Outcome::Invalid, "the frame did not spawn");
        return;
    }
    g_piece.Set(piece);
    Go(Step::HostPieceNamed);
}

void HostPick() {
    void* const piece = g_piece.Get();
    if (!piece) {
        Finish(RV::Outcome::Invalid, "the host's frame is gone");
        return;
    }
    if (!PIC::EidOf(piece)) return;
    if (!PIC::CallPick(piece, FX::Name(0))) Finish(RV::Outcome::Invalid, "the host's own pick did not run");
    else Go(Step::HostOffer);
}

// ---- the Players page ------------------------------------------------------------------------------------------------

void JudgePage() {
    if (!PD::PageShownNow() || !PD::ContentButton()) return;
    const auto shown = NS::FooterButtonShown(PD::ContentButton());
    if (!shown) {
        Finish(RV::Outcome::Invalid, "the Custom content button's visibility did not read");
        return;
    }
    if (IsHost()) {
        if (*shown) {
            Finish(RV::Outcome::Fail, "the Custom content button is on the host's Players page, with a picture on offer");
            return;
        }
        UE_LOGI("content_button_drill: host: a picture is on offer and the Players page has no Custom content button");
        Go(Step::HostWaitHeld);
        return;
    }
    if (!*shown) {
        Finish(RV::Outcome::Fail, "the guest answered Not now and its Players page has no Custom content button");
        return;
    }
    UE_LOGI("content_button_drill: client: the Players page has the Custom content button");
    Go(Step::PressContent);
}

// ---- the guest's offer window ----------------------------------------------------------------------------------------

void GuestAnswered() {
    if (ND::IsOpen(kDialog) || CP::AnswerInForce(CP::Kind::Pictures) != CP::server_memory::Answer::No) {
        if (++g_ticks > kFollowTicks) Finish(RV::Outcome::Fail, "Not now did not close the offer and answer No");
        return;
    }
    if (!CP::offer::CanReopen()) {
        Finish(RV::Outcome::Fail, "after Not now there is no window to reopen");
        return;
    }
    UE_LOGI("content_button_drill: client: the offer was answered Not now");
    Go(Step::Escape);
}

void Reopened() {
    if (!ND::IsOpen(kDialog) || !ND::IsShown()) {
        if (++g_ticks > kFollowTicks) Finish(RV::Outcome::Fail, "the press on Custom content opened no offer");
        return;
    }
    const std::string left = LeftWord();
    if (left != l10n::T(kBack)) {
        Finish(RV::Outcome::Fail, "the reopened offer's left button reads '%s', expected '%s'", left.c_str(), l10n::T(kBack));
        return;
    }
    UE_LOGI("content_button_drill: client: the button opened the offer with '%s' at the left", left.c_str());
    Go(Step::PostEscape);
}

void Closed() {
    if (!g_keySeen) {
        if (NK::ModalKeysSeen() != g_keysBefore) {
            g_keySeen = true;
            g_seenSerial = GT::DrainSerial();
        }
        return;
    }
    if (GT::DrainSerial() < g_seenSerial + 1) return;
    if (ND::IsOpen(kDialog)) {
        if (++g_ticks > kFollowTicks) Finish(RV::Outcome::Fail, "Escape was handled and the offer is still up");
        return;
    }
    if (CP::AnswerInForce(CP::Kind::Pictures) != CP::server_memory::Answer::No) {
        Finish(RV::Outcome::Fail, "Escape on the reopened offer changed the answer in force from No");
        return;
    }
    UE_LOGI("content_button_drill: client: Escape closed the offer and the answer in force is still No");
    DC::Say(kGuestHeld);
    ui::native_pointer::Release();
    Go(Step::Done);
}

void Run() {
    switch (g_step) {
    case Step::Ready:
        if (IsHost()) HostReady();
        else if (coop::players::Registry::Get().Local() && PD::WatchesLive()) Go(Step::GuestOffer);
        return;
    case Step::HostFixtureWatch:
        HostFixtures();
        return;
    case Step::HostImport:
        HostImport();
        return;
    case Step::HostPieceNamed:
        HostPick();
        return;
    case Step::HostOffer:
        // The host encodes a picture only for a peer, so it is on offer once the guest is in.
        if (CP::host_offer::AnyHostOffer()) Go(Step::Escape);
        return;
    case Step::GuestOffer:
        if (ND::IsOpen(kDialog) && ND::IsShown() && ND::TakesClicks() && LeftWord() == l10n::T(kNotNow)) Go(Step::GuestNotNow);
        return;
    case Step::GuestNotNow:
        if (Press(ND::ButtonWidget(ND::Role::Back), "Not now")) Go(Step::GuestAnswered);
        return;
    case Step::GuestAnswered:
        GuestAnswered();
        return;
    case Step::Escape:
        if (!PS::SendEscape()) Finish(RV::Outcome::Invalid, "the Escape event was not found on the local player");
        else Go(Step::Menu);
        return;
    case Step::Menu:
        if (ui::pause_menu_state::IsPauseMenuOpen() && PD::PlayersButton()) Go(Step::PressPlayers);
        return;
    case Step::PressPlayers:
        if (Press(PD::PlayersButton(), "the Players button")) Go(Step::Page);
        return;
    case Step::Page:
        JudgePage();
        return;
    case Step::PressContent:
        if (Press(PD::ContentButton(), "the Custom content button")) Go(Step::Reopened);
        return;
    case Step::Reopened:
        Reopened();
        return;
    case Step::PostEscape:
        g_keysBefore = NK::ModalKeysSeen();
        g_keySeen = false;
        if (!GW::PostKeyPress(VK_ESCAPE)) Finish(RV::Outcome::Invalid, "the game window was not found to post Escape to");
        else Go(Step::Closed);
        return;
    case Step::Closed:
        Closed();
        return;
    case Step::HostWaitHeld:
        if (DC::SeenHas(kGuestHeld))
            Finish(RV::Outcome::Pass, "no button on the host's page; the guest's opened the offer again and Escape closed it");
        return;
    case Step::Done:
        return;
    }
}

bool WaitsOnPeer(Step s) {
    return s == Step::Ready || s == Step::HostOffer || s == Step::HostWaitHeld || s == Step::GuestOffer;
}

}  // namespace

bool IgnoresCanReopen() { return Mode() == "red_always"; }

void OnMilestone(const char* milestone) {
    const std::string m(milestone);
    if (m == "hosting") g_role.store(kHost, std::memory_order_release);
    else if (m == "joined") g_role.store(kClient, std::memory_order_release);
}

void OnFrameTail() {
    if (!Armed() || g_step == Step::Done || g_role.load(std::memory_order_acquire) == kNone) return;
    if (g_stepMs == 0) {
        g_stepMs = ::GetTickCount64();
        DC::SeenHas(kFailed);   // the first Seen read starts the history of the other peer's lines
    }
    if (IsHost() && DC::SeenHas(kFailed)) {
        TakeBack();
        ui::native_pointer::Release();
        UE_LOGI("content_button_drill: the other peer failed, so no later step runs");
        Go(Step::Done);
        return;
    }
    if (::GetTickCount64() - g_stepMs > (WaitsOnPeer(g_step) ? kPeerBoundMs : kStepBoundMs)) {
        Finish(RV::Outcome::Invalid, "timed out at step %d", static_cast<int>(g_step));
        return;
    }
    Run();
}

}  // namespace coop::dev::content_button_drill
