// coop/dev/keys_drill.cpp -- see coop/dev/keys_drill.h. One script, a step a call: the steps of the arm that is set run in
// order, each asked every frame tail until it says it is over.

#include "coop/dev/keys_drill.h"

#include "coop/comms/chat_sync.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/freecam.h"
#include "coop/dev/host_tools_drill_input.h"
#include "coop/input/input_owner.h"
#include "coop/input/key_token.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/players_registry.h"
#include "coop/text/utf8_codec.h"
#include "harness/screenshot.h"
#include "mod_settings_drill_detail.h"   // scroll::ToTop, pause::SendEscape and Resume, the Binds screen
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/ui_menu.h"
#include "ue_wrap/engine/world_identity.h"
#include "ui/chat/chat_bar.h"
#include "ui/event_binds.h"
#include "ui/host_tools/host_tools_items.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/menu_key.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/multiplayer_menu.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ui/mod_keys.h"
#include "ui/pause_menu_state.h"
#include "ui/screenshot_key.h"
#include "ui/server_browser_native.h"
#include "ui/server_browser_surface.h"
#include "ui/window_filter.h"

#include <windows.h>

#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace coop::dev::keys_drill {
namespace {

namespace CR = coop::config_registry;
namespace CF = coop::config;
namespace Hands = coop::dev::host_tools_drill::input;
namespace MSD = coop::dev::mod_settings_drill::detail;
namespace EB = ui::event_binds;
namespace HT = ui::host_tools::window;
namespace IT = ui::host_tools::items;
namespace MK = ui::menu_key;
namespace MM = coop::multiplayer_menu;
namespace MS = ui::mod_settings;
namespace NS = ui::native_screen;
namespace OH = ui::mod_keys;
namespace BS = ui::server_browser_surface;
namespace RV = coop::rig_verdict;
namespace UM = ue_wrap::ui_menu;
namespace HF = coop::hint_feed;

constexpr const char* kTag = "keys-drill";
constexpr uint64_t kBoundMs = 60000;        // a step past its bound says INVALID, never FAIL
constexpr uint64_t kReadyBoundMs = 240000;
constexpr int kSettleTicks = 30;            // the frames given to a posted key after the window's queue is empty
constexpr const char* kEventName = "arirGraff_4";   // the event given F8, so the Binds screen has a key to refuse
constexpr unsigned kEventVk = VK_F8;
constexpr unsigned kShotVk = VK_F9;                  // F11 is the game's full screen switch

// The keys the drill writes or the game's Reset puts to their defaults, as the config held them.
struct Held {
    const CR::StringRow* row;
    std::string          token;
};
Held g_held[] = {{&CR::rows::chat_key, {}},          {&CR::rows::ui_menu_key, {}},      {&CR::rows::ui_screenshot_key, {}},
                 {&CR::rows::voice_ptt_key, {}},     {&CR::rows::voice_radio_ptt_key, {}}, {&CR::rows::voice_whisper_key, {}},
                 {&CR::rows::voice_mute_key, {}},    {&CR::rows::ping_key, {}},         {&CR::rows::cheats_menu_key, {}},
                 {&CR::rows::cheats_camera_key, {}}};
std::string g_heldBinds;
bool        g_heldCheats = false;   // the switch, which the drill moves
bool        g_saved = false;

bool g_done = false;
int      g_step = 0;
uint64_t g_stepMs = 0;
int      g_settle = 0;
bool     g_posted = false;      // this step's key or click has been sent
bool     g_scrolled = false;
int      g_leg = 0;
void*    g_target = nullptr;    // the row's button of the leg in hand
MS::BindsCounts g_before;
uint32_t g_fill = 0;
int      g_presses = 0;
int      g_shown = 0;
uint32_t g_accepted = 0, g_refused = 0;
uint32_t g_saves = 0, g_fails = 0, g_asks = 0;
uint64_t g_seq = 0, g_toChat = 0;
uint32_t g_answerPass = 0;
bool     g_answerSeen = false;

bool World() {
    static const bool on = CF::ResolveEnum(CR::rows::keys_drill) == "world";
    return on;
}
bool Menu() {
    static const bool on = CF::ResolveEnum(CR::rows::keys_drill) == "menu";
    return on;
}
// The red arm that is set, by its name.
bool Red(const char* arm) {
    static const std::string set = CF::ResolveEnum(CR::rows::keys_drill_red);
    return set == arm;
}

std::wstring Wide(const char* s) { return coop::text::FromUtf8Lossy(s); }

void SetCheats(bool on) { CF::SetValue(CR::rows::net_cheats, on ? "1" : "0"); }

void SaveKeys() {
    for (Held& h : g_held) h.token = CF::ResolveString(*h.row);
    g_heldBinds = EB::DevSaveBinds();
    g_heldCheats = CF::ResolveFlag(CR::rows::net_cheats);
    g_saved = true;
}

void RestoreKeys() {
    if (!g_saved) return;
    // Only what moved is written back, so the file is as the drill found it.
    for (const Held& h : g_held) {
        if (CF::ResolveString(*h.row) == h.token) continue;
        if (h.token == (h.row->row->defS ? h.row->row->defS : "")) CF::ResetValue(*h.row);
        else CF::SetValue(*h.row, h.token.c_str());
    }
    if (EB::DevSaveBinds() != g_heldBinds) EB::DevRestoreBinds(g_heldBinds);
    // With the drill's own line gone the launch's value answers again; one the ini held is written back.
    CF::ResetValue(CR::rows::net_cheats);
    if (CF::ResolveFlag(CR::rows::net_cheats) != g_heldCheats) SetCheats(g_heldCheats);
}

// The verdict, once: the mod's keys are put back first, then it is said and everything else the drill holds is given back.
void Finish(RV::Outcome o, const char* fmt, ...) {
    char what[384];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(what, sizeof(what), fmt, args);
    va_end(args);
    g_done = true;
    RestoreKeys();
    RV::Say(kTag, o, "%s", what);
    MK::DevTakeAlways(false);
    MS::DevBindsCheatRowsStay(false);
    if (coop::dev::freecam::IsActive()) coop::dev::freecam::SetActive(false);
    Hands::Release();
    ui::chat_bar::Close();
    if (HT::IsOpen()) HT::Close(kTag);
    if (BS::IsOpen()) ui::server_browser_native::Close();
    MS::DevBindsRelease("the drill ended");
    if (ui::pause_menu_state::IsPauseMenuOpen()) MSD::pause::Resume();
    ui::window_filter::SetDrillForeground(false);
}

bool Post(unsigned vk) {
    if (Hands::Key(vk)) return true;
    Finish(RV::Outcome::Invalid, "the game window was not found to post to");
    return false;
}

// True once what was posted has been read and the frames after it have passed: what it was going to do is done.
bool Drained() {
    if (Hands::Pending()) {
        g_settle = 0;
        return false;
    }
    return ++g_settle >= kSettleTicks;
}

// A click on `widget`, over as many calls as it takes; true once handled.
bool Click(void* widget, const char* what) {
    const char* invalid = nullptr;
    const bool done = Hands::Press(widget, what, invalid);
    if (invalid) Finish(RV::Outcome::Invalid, "%s: %s", what, invalid);
    return done;
}

// --- the world arm: the Binds screen -----------------------------------------------------------------------------------

bool Ready() {
    if (ue_wrap::world_identity::CurrentWorldKind() != ue_wrap::world_identity::WorldKind::Gameplay ||
        !coop::players::Registry::Get().Local() || !coop::chat_sync::SessionActive())
        return false;
    if (ui::native_surface::ModalShown() || coop::input::input_owner::CoverUp() || ui::pause_menu_state::IsPauseMenuOpen() ||
        ui::chat_bar::IsOpen() || HT::IsOpen())
        return false;
    const char* dead = "";
    if (MS::Watches(&dead) != MS::WatchState::Live) return false;
    ui::window_filter::SetDrillForeground(true);   // the rig's window need not have the focus
    SaveKeys();
    for (const CR::StringRow* row : {&CR::rows::chat_key, &CR::rows::ui_menu_key, &CR::rows::ui_screenshot_key,
                                     &CR::rows::cheats_menu_key, &CR::rows::cheats_camera_key})
        CF::ResetValue(*row);
    SetCheats(false);
    MK::DevTakeAlways(Red("take_always"));
    MS::DevBindsCheatRowsStay(Red("rows_stay"));
    UE_LOGI("%s: ready: the mod's keys and the switch are saved; the keys it changes are at their defaults, cheats off", kTag);
    return true;
}

// The event's bind, made as the Tools window makes it.
bool BindEvent() {
    if (!g_posted) {
        g_accepted = EB::ReadEventBindStats().accepted;
        g_refused = EB::ReadEventBindStats().refused;
        EB::BeginEventBindCapture(kEventName);
        EB::RecordEventBindKey(static_cast<uint16_t>(kEventVk), 0);
        g_posted = true;
    }
    const EB::EventBindStats s = EB::ReadEventBindStats();
    if (s.refused > g_refused) {
        Finish(RV::Outcome::Invalid, "F8 could not be bound to %s on this machine", kEventName);
        return false;
    }
    return s.accepted > g_accepted && EB::EventBindsLive();
}

bool OpenPause() {
    if (!g_posted) {
        if (!MSD::pause::SendEscape()) {
            Finish(RV::Outcome::Invalid, "the Escape event was not found on the local player");
            return false;
        }
        g_posted = true;
        g_fill = MS::Seen().fill;
    }
    return ui::pause_menu_state::IsPauseMenuOpen() && UM::PauseMenu();
}

bool OpenSettings() {
    if (!g_posted) {
        void* const menu = UM::PauseMenu();
        if (!Click(menu ? NS::DonorField(menu, L"button_Settings") : nullptr, "the pause menu's Settings button")) return false;
        g_posted = true;
    }
    if (const char* failure = MS::BuildFailure()) {
        Finish(RV::Outcome::Invalid, "%s", failure);
        return false;
    }
    return MS::Built() && MS::Seen().fill > g_fill;
}

bool OpenBinds() {
    if (!g_posted) {
        if (!Click(NS::DonorField(MS::Screen(), L"button_binds"), "the settings screen's Binds button")) return false;
        g_posted = true;
    }
    if (const char* failure = MS::BindsFailure()) {
        Finish(RV::Outcome::Fail, "the key rows were not built: %s", failure);
        return false;
    }
    return MS::BindsListed() && MS::BindsHeld();
}

// The rows of the chat, the server list and the screenshot show the keys `chat`, `menu` and `shot`, and the two cheat
// rows their defaults.
bool RowsShow(const char* chat, const char* menu, const char* shot, const char* when) {
    const struct {
        const CR::StringRow* row;
        const char*          shown;
    } rows[] = {{&CR::rows::chat_key, chat}, {&CR::rows::ui_menu_key, menu}, {&CR::rows::ui_screenshot_key, shot},
                {&CR::rows::cheats_menu_key, "F1"}, {&CR::rows::cheats_camera_key, "Home"}};
    for (const auto& r : rows) {
        std::wstring shown;
        if (!MS::BindsShownKey(r.row->row, shown) || shown != Wide(r.shown)) {
            Finish(RV::Outcome::Fail, "%s the row of %s shows '%ls', wanted '%s'", when, r.row->row->key, shown.c_str(), r.shown);
            return false;
        }
    }
    return true;
}

bool DefaultsShown() { return RowsShow("T", "F1", "F12", "on opening the screen"); }

// The cheats' two lines stand, or do not; the server list's stands either way.
bool CheatRowsAre(bool listed) {
    for (const CR::StringRow* row : {&CR::rows::cheats_menu_key, &CR::rows::cheats_camera_key}) {
        if (MS::BindsRowShown(row->row) == listed) continue;
        Finish(RV::Outcome::Fail, "with cheats %s the row of %s %s", listed ? "on" : "off", row->row->key,
               listed ? "is not listed" : "still stands");
        return false;
    }
    if (MS::BindsRowShown(CR::rows::ui_menu_key.row)) return true;
    Finish(RV::Outcome::Fail, "the server list's row is not listed");
    return false;
}

bool CheatRowsHidden() { return CheatRowsAre(false); }

// The switch turned on under the open screen: the two lines come without the screen being opened again.
bool CheatsOnRows() {
    if (!g_posted) {
        SetCheats(true);
        g_posted = true;
    }
    if (!MS::BindsRowShown(CR::rows::cheats_menu_key.row) && !Drained()) return false;
    return CheatRowsAre(true);
}

// A picture of the key rows as they stand, for a person to look at: the last of them at the foot of the view.
bool Shoot(const wchar_t* file) {
    if (!g_posted) {
        const char* why = "";
        const MSD::Pace pace = MSD::scroll::ToView(MS::BindsScroll(), MS::BindsButton(CR::rows::ui_screenshot_key.row),
                                                   g_scrolled, "the screenshot row", why,
                                                   ue_wrap::umg::ScrollWhere::BottomOrRight);
        if (pace == MSD::Pace::Invalid) Finish(RV::Outcome::Invalid, "%s", why);
        g_posted = pace == MSD::Pace::Done;
        return false;
    }
    if (!Drained()) return false;
    const bool written = harness::screenshot::CaptureNamed(file);
    UE_LOGI("%s: shot coop-screenshots/%ls %s", kTag, file, written ? "written" : "NOT written");
    return true;
}
bool ShootOff() { return Shoot(L"keys-binds-cheats-off.png"); }
bool ShootOn() { return Shoot(L"keys-binds-cheats-on.png"); }

// One key given to one row, as a player gives it: the row's button, then the key.
struct Leg {
    const CR::StringRow* row;
    unsigned             vk;       // 0: the key the menu row holds when the leg runs
    const char*          holds;    // the key the row shows after it
    bool                 refused;  // and whether the row says why the key was not taken
    const char*          what;
};
const Leg kLegs[] = {
    {&CR::rows::chat_key, 0, "T", true, "the menu key given to the chat"},
    {&CR::rows::cheats_menu_key, 'K', "K", false, "K given to the cheat menu"},
    {&CR::rows::cheats_menu_key, VK_F1, "F1", false, "the server list's key given to the cheat menu"},
    {&CR::rows::cheats_menu_key, 'K', "K", false, "K given back to the cheat menu"},
    {&CR::rows::cheats_menu_key, 'T', "K", true, "the chat's key given to the cheat menu"},
    {&CR::rows::cheats_camera_key, 'J', "J", false, "J given to the free camera"},
    {&CR::rows::chat_key, 'Y', "Y", false, "Y given to the chat"},
    {&CR::rows::chat_key, kEventVk, "Y", true, "an event's key given to the chat"},
    {&CR::rows::ui_screenshot_key, kShotVk, "F9", false, "F9 given to the screenshot"},
};
constexpr int kLegCount = static_cast<int>(sizeof(kLegs) / sizeof(kLegs[0]));

enum class LegStep { Scroll, Click, Armed, Judge };
LegStep g_legStep = LegStep::Scroll;

bool JudgeLeg(const Leg& leg) {
    std::wstring shown, name;
    if (!MS::BindsShownKey(leg.row->row, shown) || shown != Wide(leg.holds)) {
        Finish(RV::Outcome::Fail, "after %s the row shows '%ls', wanted '%s'", leg.what, shown.c_str(), leg.holds);
        return false;
    }
    // A refused key's reason stands after the row's name, behind " -- ", in every language.
    if (!MS::BindsShownName(leg.row->row, name) || (name.find(L" -- ") != std::wstring::npos) != leg.refused) {
        Finish(RV::Outcome::Fail, "after %s the row's name is '%ls'", leg.what, name.c_str());
        return false;
    }
    UE_LOGI("%s: %s: the row shows '%ls'%s", kTag, leg.what, shown.c_str(), leg.refused ? ", refused in words" : "");
    return true;
}

// The legs in order. The Binds screen takes the press that follows a row's button, so a key that did not reach it is a key the
// mod took from the game.
bool GiveKeys() {
    const Leg& leg = kLegs[g_leg];
    switch (g_legStep) {
    case LegStep::Scroll: {
        g_target = MS::BindsButton(leg.row->row);
        const char* why = "";
        const MSD::Pace pace = MSD::scroll::ToTop(MS::BindsScroll(), g_target, g_scrolled, leg.what, why);
        if (pace == MSD::Pace::Invalid) Finish(RV::Outcome::Invalid, "%s", why);
        if (pace == MSD::Pace::Done) {
            Hands::Forget();
            g_legStep = LegStep::Click;
        }
        return false;
    }
    case LegStep::Click:
        if (Click(g_target, leg.what)) g_legStep = LegStep::Armed;
        return false;
    case LegStep::Armed: {
        void* const active = NS::DonorField(MS::BindsScreen(), L"activeBind");
        if (!active || NS::DonorField(active, L"button_bind") != g_target) return false;
        g_before = MS::BindsSeen();
        if (!Post(leg.vk ? leg.vk : OH::MenuVk())) return false;
        g_settle = 0;
        g_legStep = LegStep::Judge;
        return false;
    }
    case LegStep::Judge:
        if (MS::BindsSeen().captures <= g_before.captures) {
            if (Drained()) Finish(RV::Outcome::Fail, "%s: the key never reached the Binds screen", leg.what);
            return false;
        }
        if (!JudgeLeg(leg)) return false;
        g_legStep = LegStep::Scroll;
        g_scrolled = false;
        g_stepMs = ::GetTickCount64();   // each leg has the step's whole bound
        return ++g_leg == kLegCount;
    }
    return false;
}

bool LeaveBinds() {
    if (!g_posted) {
        if (!Click(NS::DonorField(MS::BindsScreen(), L"button_exit"), "the Binds screen's Back button")) return false;
        g_posted = true;
    }
    return !MS::BindsHeld();
}

// The settings screen's own Back, to the first page of `menu`, where its Settings button stands.
bool LeaveSettingsOf(void* menu) {
    if (!g_posted) {
        if (!Click(NS::DonorField(MS::Screen(), L"button_exit"), "the settings screen's Back button")) return false;
        g_posted = true;
    }
    const std::optional<int32_t> page = MSD::escape::ActiveIndex(menu);
    return page && *page == 0;
}
bool LeaveSettings() { return LeaveSettingsOf(UM::PauseMenu()); }

bool ClosePause() {
    if (!g_posted) {
        if (!MSD::pause::Resume()) {
            Finish(RV::Outcome::Invalid, "the pause menu has no resume");
            return false;
        }
        g_posted = true;
    }
    return !ui::pause_menu_state::IsPauseMenuOpen();
}

// --- the world arm: the changed keys, pressed --------------------------------------------------------------------------

bool KeysFree() {
    return coop::input::input_owner::KeyFreeOfTextOwner('K') && ui::window_filter::ChatOpenBlocker(true).empty();
}

// K, the cheat menu's new key, opens the Tools window, or closes it: the press is answered and the window stands as asked.
bool PressK(bool open) {
    if (!g_posted) {
        g_presses = MK::DevPresses();
        if (!Post('K')) return false;
        g_posted = true;
    }
    if (MK::DevPresses() <= g_presses) {
        if (Drained()) Finish(RV::Outcome::Fail, "K does nothing: the menu key answered no press");
        return false;
    }
    if (HT::IsOpen() != open) {
        Finish(RV::Outcome::Fail, "K on the changed menu key answered '%s'", MK::DevAnswer());
        return false;
    }
    UE_LOGI("%s: K: %s", kTag, MK::DevAnswer());
    return true;
}
bool OpenByK() { return (g_posted || KeysFree()) && PressK(true); }
bool CloseByK() { return PressK(false); }

// F1, then K: K's press alone is answered and opens the window, so F1, the server list's key, is the game's in a world.
bool OldKeyNothing() {
    if (!g_posted) {
        if (!KeysFree()) return false;
        g_presses = MK::DevPresses();
        if (!Post(VK_F1) || !Post('K')) return false;
        g_posted = true;
    }
    if (MK::DevPresses() <= g_presses) {
        if (Drained()) Finish(RV::Outcome::Fail, "K does nothing after F1: the menu key answered no press");
        return false;
    }
    if (!Drained()) return false;
    if (MK::DevPresses() != g_presses + 1 || !HT::IsOpen()) {
        Finish(RV::Outcome::Fail, "F1 still acts with the cheat menu on K: %d presses answered, the window is %s",
               MK::DevPresses() - g_presses, HT::IsOpen() ? "open" : "closed");
        return false;
    }
    UE_LOGI("%s: F1 did nothing of ours and K opened the Tools window", kTag);
    return true;
}

// K typed into the Items search types: the window stays and the list narrows.
bool TypeK() {
    switch (g_leg) {
    case 0:
        if (!Click(IT::DevSearchBox(), "the Items search box")) return false;
        g_leg = 1;
        return false;
    case 1:
        if (!IT::DevSearchFocused()) return false;
        g_shown = IT::DevCount();
        if (!Post('K')) return false;
        g_settle = 0;
        g_leg = 2;
        return false;
    default:
        if (!HT::IsOpen()) {
            Finish(RV::Outcome::Fail, "K typed into the Items search closed the Tools window");
            return false;
        }
        if (IT::DevCount() == g_shown) {
            if (Drained()) Finish(RV::Outcome::Fail, "K does nothing in the Items search: the list did not narrow");
            return false;
        }
        if (!Drained()) return false;
        UE_LOGI("%s: K typed into the Items search: the window stayed, %d items listed of %d", kTag, IT::DevCount(), g_shown);
        HT::Close(kTag);
        return true;
    }
}

// The camera on J: Home, its old key, is the game's, and J turns it on and off.
bool CameraByJ() {
    switch (g_leg) {
    case 0:
        if (!KeysFree() || !Post(VK_HOME)) return false;
        break;
    case 1:
        if (!Drained()) return false;
        if (coop::dev::freecam::IsActive()) {
            Finish(RV::Outcome::Fail, "Home still turns the camera on with its key on J");
            return false;
        }
        if (!Post('J')) return false;
        break;
    case 2:
        if (!coop::dev::freecam::IsActive()) {
            if (Drained()) Finish(RV::Outcome::Fail, "J does nothing: the camera did not turn on");
            return false;
        }
        if (!Drained() || !Post('J')) return false;
        break;
    default:
        if (coop::dev::freecam::IsActive()) {
            if (Drained()) Finish(RV::Outcome::Fail, "J does not turn the camera off");
            return false;
        }
        UE_LOGI("%s: Home did nothing of ours and J turned the camera on and off", kTag);
        return true;
    }
    g_settle = 0;
    ++g_leg;
    return false;
}

// The chat on Y: the typing bar opens with nothing in it.
bool OpenChat() {
    if (!g_posted) {
        if (HT::IsOpen() || ui::native_surface::ModalShown() || !KeysFree()) return false;
        if (!Post('Y')) return false;
        g_posted = true;
    }
    if (!ui::chat_bar::IsOpen()) {
        if (Drained()) Finish(RV::Outcome::Fail, "Y does nothing: no typing bar opened");
        return false;
    }
    if (!ui::chat_bar::ReadForDrill().fieldActive || !Drained()) return false;
    const ui::chat_bar::DrillView bar = ui::chat_bar::ReadForDrill();
    if (bar.line[0]) {
        Finish(RV::Outcome::Fail, "the chat key typed into the bar it opened: '%s'", ue_wrap::log::Text(bar.line).c_str());
        return false;
    }
    UE_LOGI("%s: Y opened the typing bar, empty", kTag);
    ui::chat_bar::Close();
    return true;
}

// F9: a picture is written, and the feed names it from the game's folder.
bool Screenshot() {
    if (!g_posted) {
        if (ui::chat_bar::IsOpen() || !KeysFree()) return false;
        const ui::screenshot_key::Shots s = ui::screenshot_key::Seen();
        g_saves = s.saved;
        g_fails = s.failed;
        g_asks = s.asked + s.refused;
        g_seq = HF::NewestSeq();
        g_toChat = HF::Read().toChat;
        if (!Post(kShotVk)) return false;
        g_posted = true;
    }
    const ui::screenshot_key::Shots s = ui::screenshot_key::Seen();
    if (s.asked + s.refused == g_asks) {
        if (Drained()) Finish(RV::Outcome::Fail, "F9 does nothing: the screenshot key saw no press");
        return false;
    }
    if (s.failed > g_fails) {
        Finish(RV::Outcome::Fail, "the changed screenshot key saved no picture");
        return false;
    }
    if (s.saved <= g_saves) return false;
    if (s.file.rfind(L"coop-screenshots\\", 0) != 0 || !harness::screenshot::Exists(s.file)) {
        Finish(RV::Outcome::Fail, "the picture '%ls' is not in the game's coop-screenshots folder", s.file.c_str());
        return false;
    }
    if (HF::CountEmitted(s.line, g_seq) == 0 && (HF::PlaceNow(HF::Kind::Confirm) == HF::Place::Popup || HF::Read().toChat <= g_toChat)) return false;
    UE_LOGI("%s: F9 saved %ls and the feed said so", kTag, s.file.c_str());
    return true;
}

// The game's own Reset puts the three keys back with its own.
// It also resets the game's own binds on this install, which the drill does not put back.
bool GameReset() {
    if (!g_posted) {
        if (!g_target) {
            g_target = NS::DonorField(MS::BindsScreen(), L"button_reset");
            g_before = MS::BindsSeen();
        }
        if (!Click(g_target, "the game's own Reset button")) return false;
        g_posted = true;
    }
    const MS::BindsCounts seen = MS::BindsSeen();
    if (seen.gameResets <= g_before.gameResets || seen.gens <= g_before.gens) return false;
    return RowsShow("T", "F1", "F12", "after the game's Reset");
}

bool Pass() {
    Finish(RV::Outcome::Pass,
           "the cheat rows were hidden with cheats off and listed with them on, keys were changed in the game's Binds screen "
           "and a key in use was refused in words, K opened and closed the Tools window and typed into its search while F1 "
           "did nothing, J turned the camera on and off while Home did nothing, Y opened an empty typing bar, F9 saved a "
           "picture the feed named, and the game's Reset put the keys back");
    return false;
}

// --- the menu arm ------------------------------------------------------------------------------------------------------

void* BareMenu() {
    void* const menu = UM::GamemodeMenu();
    if (!menu || !MM::IsInjectedInto(menu) || ui::server_browser_native::BuildCount() == 0) return nullptr;
    return menu;
}

bool MenuReady() {
    void* const menu = BareMenu();
    const char* dead = "";
    if (!menu || BS::IsOpen() || UM::MainPageBlocker(menu) || ui::native_surface::ModalShown() ||
        MS::Watches(&dead) != MS::WatchState::Live)
        return false;
    ui::window_filter::SetDrillForeground(true);
    SaveKeys();
    CF::ResetValue(CR::rows::ui_menu_key);
    CF::SetValue(CR::rows::cheats_menu_key, coop::input::key_token::TokenOfVk('K').c_str());
    SetCheats(false);
    MS::DevBindsCheatRowsStay(Red("rows_stay"));
    return true;
}

// The press in hand has been answered and a main-menu pass has run since, which performs an open or close of the browser.
bool MenuSettled(int answers) {
    if (MK::DevPresses() < g_presses + answers) return false;
    if (!g_answerSeen) {
        g_answerSeen = true;
        g_answerPass = MM::MenuPasses();
        return false;
    }
    return MM::MenuPasses() > g_answerPass;
}

// F1, the server list's key, with the cheat menu on K; `cheatKeyFirst` posts K before it, which is the game's here.
bool MenuPress(bool cheatKeyFirst, bool open) {
    if (!g_posted) {
        if (OH::CheatMenuVk() != 'K') return false;   // the row's change is heard a task after it was set
        g_presses = MK::DevPresses();
        g_answerSeen = false;
        if (cheatKeyFirst && !Post('K')) return false;
        if (!Post(VK_F1)) return false;
        g_posted = true;
    }
    if (MK::DevPresses() <= g_presses) {
        if (Drained()) Finish(RV::Outcome::Fail, "F1 does nothing in the main menu with the cheat menu on K");
        return false;
    }
    if (!MenuSettled(1) || !Drained()) return false;
    if (MK::DevPresses() != g_presses + 1 || BS::IsOpen() != open) {
        Finish(RV::Outcome::Fail, "%s with the cheat menu on K: %d presses answered, the last '%s', the server browser is %s",
               cheatKeyFirst ? "K then F1" : "F1", MK::DevPresses() - g_presses, MK::DevAnswer(), BS::IsOpen() ? "open" : "closed");
        return false;
    }
    UE_LOGI("%s: %s: %s", kTag, cheatKeyFirst ? "K then F1" : "F1", MK::DevAnswer());
    return true;
}
bool MenuOpen() { return MenuPress(false, true); }
bool MenuClose() { return MenuPress(false, false); }
bool MenuCheatKey() { return MenuPress(true, true); }

// The main menu's own Settings button: the screen is built and filled as from the pause menu.
bool OpenMainSettings() {
    if (!g_posted) {
        void* const menu = BareMenu();
        // Read once, before the click: the screen fills within the frame the click lands in.
        static int sFillStep = -1;
        if (sFillStep != g_step) {
            sFillStep = g_step;
            g_fill = MS::Seen().fill;
        }
        if (!Click(menu ? NS::DonorField(menu, L"button_Settings") : nullptr, "the main menu's Settings button")) return false;
        g_posted = true;
    }
    if (const char* failure = MS::BuildFailure()) {
        Finish(RV::Outcome::Invalid, "%s", failure);
        return false;
    }
    return MS::Built() && MS::Seen().fill > g_fill;
}
bool LeaveMainSettings() { return LeaveSettingsOf(UM::GamemodeMenu()); }
// The switch turned on with the Binds screen shut: the main menu reads the row when the screen is opened.
bool CheatsOnInMenu() {
    SetCheats(true);
    return true;
}
bool CheatRowsListed() { return CheatRowsAre(true); }
bool MenuPass() {
    Finish(RV::Outcome::Pass,
           "with the cheat menu on K, F1 opened and closed the server browser and K did nothing of ours; the cheat rows were "
           "hidden in the Binds screen with cheats off and listed with them on");
    return false;
}

// --- the script --------------------------------------------------------------------------------------------------------

struct Step {
    bool (*run)();
    const char* waits;
};
const Step kWorld[] = {
    {&Ready, "a hosting player in a world with nothing of ours up"},
    {&BindEvent, "F8 to be bound to an event"},
    {&OpenPause, "the pause menu"},
    {&OpenSettings, "the pause menu's Settings screen"},
    {&OpenBinds, "the Binds screen with the mod's rows"},
    {&CheatRowsHidden, "the rows with cheats off"},
    {&ShootOff, "the picture with cheats off"},
    {&CheatsOnRows, "the cheat rows with cheats on"},
    {&ShootOn, "the picture with cheats on"},
    {&DefaultsShown, "the rows to show the default keys"},
    {&GiveKeys, "a key given to a row"},
    {&LeaveBinds, "the Binds screen's Back"},
    {&LeaveSettings, "the settings screen's Back"},
    {&ClosePause, "the pause menu to close"},
    {&OpenByK, "K to open the Tools window"},
    {&CloseByK, "K to close the Tools window"},
    {&OldKeyNothing, "F1 and K to be answered"},
    {&TypeK, "K to be typed into the Items search"},
    {&CameraByJ, "Home and J to be answered"},
    {&OpenChat, "Y to open the typing bar"},
    {&Screenshot, "F9's picture and its line in the feed"},
    {&OpenPause, "the pause menu again"},
    {&OpenSettings, "the Settings screen again"},
    {&OpenBinds, "the Binds screen again"},
    {&GameReset, "the game's Reset to put the keys back"},
    {&LeaveBinds, "the Binds screen's Back"},
    {&LeaveSettings, "the settings screen's Back"},
    {&ClosePause, "the pause menu to close"},
    {&Pass, "the verdict"},
};
const Step kMenu[] = {
    {&MenuReady, "the bare main menu with the server browser built and closed"},
    {&MenuOpen, "F1 to open the server browser"},
    {&MenuClose, "F1 to close the server browser"},
    {&MenuCheatKey, "K and F1 to be answered"},
    {&MenuClose, "F1 to close the server browser again"},
    {&OpenMainSettings, "the main menu's Settings screen"},
    {&OpenBinds, "the Binds screen with the mod's rows"},
    {&CheatRowsHidden, "the rows with cheats off"},
    {&LeaveBinds, "the Binds screen's Back"},
    {&CheatsOnInMenu, "the switch on"},
    {&OpenBinds, "the Binds screen again"},
    {&CheatRowsListed, "the rows with cheats on"},
    {&LeaveBinds, "the Binds screen's Back"},
    {&LeaveMainSettings, "the settings screen's Back"},
    {&MenuPass, "the verdict"},
};

}  // namespace

void OnFrameTail() {
    if (g_done || (!World() && !Menu())) return;
    const Step& step = World() ? kWorld[g_step] : kMenu[g_step];
    const uint64_t now = ::GetTickCount64();
    if (g_stepMs == 0) g_stepMs = now;
    if (now - g_stepMs > (g_step == 0 ? kReadyBoundMs : kBoundMs)) {
        Finish(RV::Outcome::Invalid, "timed out waiting for %s", step.waits);
        return;
    }
    if (!step.run() || g_done) return;
    UE_LOGI("%s: step %d done: %s", kTag, g_step, step.waits);
    ++g_step;
    g_stepMs = 0;
    g_settle = 0;
    g_leg = 0;
    g_posted = false;
    g_scrolled = false;
    g_target = nullptr;
    Hands::Forget();
}

}  // namespace coop::dev::keys_drill
