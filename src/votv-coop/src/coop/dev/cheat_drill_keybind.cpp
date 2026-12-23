// coop/dev/cheat_drill_keybind.cpp -- the cheat drill's arm M (see coop/dev/cheat_drill.h): a key bound to an event in the
// Events pane. Each peer records its presses from a thread of its own, as the window procedure may; on each:
//   * the game's axis rows read from their own struct (the cooked mouseX and mouseY);
//   * a key the game binds itself (E) and one of Multivoid's own (T) are refused, each naming what the key does;
//   * a dangerous event is bound only with Ctrl held;
//   * a free key (F8) is bound, and its press fires the event once, on the game thread. The host then posts the key to the
//     game window: the window filter (ui/window_filter) takes it and it fires the event once more. It opens a dialog of
//     ours and posts the key again: the filter must not take it;
//   * the client's press of a Safe event is run by the host (answered Ok); its key for a story event is not taken.
// The host judges by its own counts, the client by what it was answered. The red arms, dev rows on BOTH peers, each of which
// must FAIL: event_bind_conflict_check_off binds E, event_bind_direct_fire fires in the thread that recorded the press,
// event_bind_open_check_off lets the client's story key through; and on the host event_bind_window_off lets the posted key by
// and event_bind_modal_check_off takes the posted key with the dialog up.

#include "cheat_drill_shared.h"

#include "coop/cheats/cheat_request.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/game_window.h"
#include "coop/input/game_key_use.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/world/event_fire_sync.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/input_settings.h"
#include "ui/cheat_event_binds.h"
#include "ui/imgui_overlay.h"
#include "ui/native_dialog.h"
#include "ui/native_surface.h"
#include "ui/pause_menu_state.h"

#include <windows.h>

#include <cstring>
#include <string>
#include <vector>
#include <thread>

namespace coop::dev::cheat_drill::detail {
namespace {

namespace DC = coop::dev::drill_chat;
namespace CH = coop::cheats;
namespace CP = ui::cheat_panes;
namespace GW = coop::dev::game_window;
namespace ND = ui::native_dialog;
using coop::net::CheatReason;

// Not events the other arms fire. F7, F8 and F9 are free in the game's own key table, E is its "use" key. The story event is
// Dangerous too, so its key is a Ctrl combination (Ctrl+F7): the press then matches the bind and the client's open-to-players
// question is what stops it.
constexpr const char* kHostEvent = "arirGraff_4";
constexpr const char* kClientEvent = "arirGraff_6";
constexpr const char* kStoryEvent = "obelisk";
constexpr uint16_t kGameKey = 'E';
constexpr uint16_t kOurKey = 'T';   // Multivoid's chat key
constexpr uint16_t kFreeKey = VK_F8;
constexpr uint16_t kStoryKey = VK_F7;
constexpr const char* kDangerEvent = "begos";   // Risk::Dangerous: its button asks for Ctrl+click
constexpr uint16_t kDangerKey = VK_F9;
constexpr const char* kModalTag = "cheat_drill_modal";   // the dialog the posted key is pressed behind

enum Stage : int {
    kReadAxisRows = 0, kCaptureGameKey, kWaitRefused, kCaptureOurKey, kWaitOurRefused, kCaptureDanger, kWaitDanger,
    kCaptureDangerCtrl, kWaitDangerCtrl, kCaptureFreeKey, kWaitAccepted, kPress, kWaitFire,
    kPostKey, kWaitPost, kOpenModal, kWaitModal, kWaitModalPost, kCaptureStory, kWaitStory, kPressStory, kCleanup
};

template <class Fn>
void OnOtherThread(Fn fn) {
    std::thread t(std::move(fn));
    t.join();
}

// The Bind click, then the key recorded from another thread. True when the capture took the key.
bool Capture(const char* eventName, uint16_t vk, uint8_t mods = 0) {
    CP::BeginEventBindCapture(eventName, CP::CaptureOwner::Menu);
    bool taken = false;
    OnOtherThread([&] { taken = CP::RecordEventBindKey(vk, mods); });
    return taken;
}

bool Press(uint16_t vk, uint8_t mods = 0) {
    bool taken = false;
    OnOtherThread([&] { taken = CP::PressEventBindKey(vk, mods, false); });
    return taken;
}

void Rebase() {
    const CP::EventBindStats s = CP::ReadEventBindStats();
    g.bindBase[0] = s.accepted;
    g.bindBase[1] = s.refused;
    g.bindBase[2] = s.fired;
    g.bindBase[3] = s.firedOffGameThread;
    g.postBase[0] = s.postMet;
    g.postBase[1] = s.postTaken;
}

// The arm leaves nothing bound (a bind is written to multivoid.ini) and no dialog up.
void CleanUp() {
    ND::Close(kModalTag);
    CP::WatchDrillPost(0);
    CP::ClearEventBind(kHostEvent);
    CP::ClearEventBind(kClientEvent);
    CP::ClearEventBind(kStoryEvent);
    CP::ClearEventBind(kDangerEvent);
}

// A FAIL is decided by an event and said at once; a bound says INVALID.
void Fail(bool host, const std::string& why) {
    CleanUp();
    if (host) Verdict("host", false, "M: " + why);
    else ClientFail("M", why);
}
void Bad(bool host, const std::string& why) {
    CleanUp();
    if (host) Invalid("host", "M: " + why);
    else ClientInvalid("M", why);
}

// This peer's own half of the arm. True once every stage passed; a failure has said its verdict and the run is over.
bool LocalHalf(bool host) {
    const char* const ev = host ? kHostEvent : kClientEvent;
    const CP::EventBindStats st = CP::ReadEventBindStats();
    switch (static_cast<Stage>(g.stage)) {
    case kReadAxisRows: {
        // The game's axis rows are read from their own struct, not the action rows': this game declares exactly two, the
        // mouse (cooked DefaultInput.ini lines 162-163: mouseY on MouseY, mouseX on MouseX). Read at the action row's key
        // offset they come out as "None" or nothing, so the table would not read at all.
        std::vector<ue_wrap::input_settings::KeyUse> rows;
        if (!ue_wrap::input_settings::ReadMappings(rows)) { Bad(host, "the game's key table does not read"); return false; }
        int axes = 0;
        for (const auto& u : rows) {
            if (!u.axis) continue;
            ++axes;
            const bool y = _stricmp(u.action.c_str(), "mouseY") == 0;
            const bool x = _stricmp(u.action.c_str(), "mouseX") == 0;
            if ((!x && !y) || _stricmp(u.key.c_str(), x ? "MouseX" : "MouseY") != 0) {
                Fail(host, "an axis row reads as " + u.action + " on key '" + u.key + "', not the cooked mouseX/mouseY rows");
                return false;
            }
        }
        if (axes != 2) { Fail(host, "the game's table has " + std::to_string(axes) + " axis rows, not the cooked two"); return false; }
        UE_LOGI("%s %s M: the axis rows read as the cooked mouseX and mouseY", kTag, host ? "host" : "client");
        g.stage = kCaptureGameKey;
        return false;
    }
    case kCaptureGameKey:
        Rebase();
        if (!Capture(ev, kGameKey)) { Fail(host, "the capture did not take the key it was handed"); return false; }
        g.stage = kWaitRefused;
        g.stepAt = Now();
        return false;
    case kWaitRefused: {
        if (st.accepted > g.bindBase[0]) {
            Fail(host, std::string("the game's own key E was bound to ") + ev + " (its use key is not refused)");
            return false;
        }
        if (st.refused <= g.bindBase[1]) {
            if (Timed(kEffectBoundMs)) Bad(host, "the game thread never judged the key");
            return false;
        }
        const std::string actions = CP::EventBindRefusedActions();
        if (actions.find("use") == std::string::npos) {
            Fail(host, "the refusal does not name the game's use action: '" + actions + "'");
            return false;
        }
        if (!CP::EventBindText(ev).empty()) { Fail(host, "a refused key is bound all the same"); return false; }
        UE_LOGI("%s %s M: E was refused, naming the game's actions [%s]", kTag, host ? "host" : "client", actions.c_str());
        g.stage = kCaptureOurKey;
        return false;
    }
    case kCaptureOurKey:
        Rebase();
        if (!Capture(ev, kOurKey)) { Fail(host, "the capture did not take the key it was handed"); return false; }
        g.stage = kWaitOurRefused;
        g.stepAt = Now();
        return false;
    case kWaitOurRefused: {
        if (st.accepted > g.bindBase[0]) {
            Fail(host, std::string("Multivoid's own chat key T was bound to ") + ev);
            return false;
        }
        if (st.refused <= g.bindBase[1]) {
            if (Timed(kEffectBoundMs)) Bad(host, "the game thread never judged the key");
            return false;
        }
        const std::string actions = CP::EventBindRefusedActions();
        if (actions != "chat") { Fail(host, "the refusal does not name Multivoid's chat: '" + actions + "'"); return false; }
        if (!CP::EventBindText(ev).empty()) { Fail(host, "a refused key is bound all the same"); return false; }
        UE_LOGI("%s %s M: T was refused, naming Multivoid's %s", kTag, host ? "host" : "client", actions.c_str());
        g.stage = kCaptureDanger;
        return false;
    }
    case kCaptureDanger:
        Rebase();
        if (!Capture(kDangerEvent, kDangerKey)) { Fail(host, "the capture did not take the key it was handed"); return false; }
        g.stage = kWaitDanger;
        g.stepAt = Now();
        return false;
    case kWaitDanger:
        if (st.accepted > g.bindBase[0]) { Fail(host, "a dangerous event was bound to a key held without Ctrl"); return false; }
        if (st.refused <= g.bindBase[1]) {
            if (Timed(kEffectBoundMs)) Bad(host, "the game thread never judged the key");
            return false;
        }
        if (!CP::EventBindText(kDangerEvent).empty()) { Fail(host, "a refused key is bound all the same"); return false; }
        g.stage = kCaptureDangerCtrl;
        return false;
    case kCaptureDangerCtrl:
        Rebase();
        if (!Capture(kDangerEvent, kDangerKey, coop::input::game_key_use::kCtrl)) {
            Fail(host, "the capture did not take the key it was handed");
            return false;
        }
        g.stage = kWaitDangerCtrl;
        g.stepAt = Now();
        return false;
    case kWaitDangerCtrl:
        if (st.refused > g.bindBase[1]) {
            Fail(host, "Ctrl+F9 for a dangerous event was refused naming [" + CP::EventBindRefusedActions() + "]");
            return false;
        }
        if (st.accepted <= g.bindBase[0]) {
            if (Timed(kEffectBoundMs)) Bad(host, "the game thread never took the key");
            return false;
        }
        if (CP::EventBindText(kDangerEvent) != "Ctrl+F9") { Fail(host, "the dangerous event is not bound to Ctrl+F9"); return false; }
        CP::ClearEventBind(kDangerEvent);
        UE_LOGI("%s %s M: a dangerous event took Ctrl+F9 only", kTag, host ? "host" : "client");
        g.stage = kCaptureFreeKey;
        return false;
    case kCaptureFreeKey:
        Rebase();
        if (!Capture(ev, kFreeKey)) { Fail(host, "the capture did not take the key it was handed"); return false; }
        g.stage = kWaitAccepted;
        g.stepAt = Now();
        return false;
    case kWaitAccepted:
        if (st.refused > g.bindBase[1]) {
            Fail(host, "F8, a key the game does not bind, was refused naming [" + CP::EventBindRefusedActions() + "]");
            return false;
        }
        if (st.accepted <= g.bindBase[0]) {
            if (Timed(kEffectBoundMs)) Bad(host, "the game thread never took the key");
            return false;
        }
        if (CP::EventBindText(ev) != "F8") { Fail(host, "the event is bound to '" + CP::EventBindText(ev) + "', not F8"); return false; }
        g.stage = kPress;
        return false;
    case kPress:
        if (host) {
            g.fires = coop::event_fire_sync::HostFireCount();
            Rebase();
            if (!Press(kFreeKey)) { Fail(host, "the press of the bound key was not taken"); return false; }
        } else {
            // The client's press is a request to the host: it goes only when the client's own bucket holds a token.
            if (!g.sent && !CH::CanAsk(1)) {
                if (Timed(kSyncBoundMs)) Bad(host, "the request mirror never refilled");
                return false;
            }
            g.resultIdx = g_nResults;
            Rebase();
            if (!Press(kFreeKey)) { Fail(host, "the press of the bound key was not taken"); return false; }
        }
        g.sent = true;
        g.stage = kWaitFire;
        g.stepAt = Now();
        return false;
    case kWaitFire: {
        if (st.firedOffGameThread > g.bindBase[3]) {
            Fail(host, "the bound key's event was fired on the thread that recorded the press, not the game thread");
            return false;
        }
        if (st.fired > g.bindBase[2] + 1) { Fail(host, "one press fired the event " + std::to_string(st.fired - g.bindBase[2]) + " times"); return false; }
        if (host) {
            if (coop::event_fire_sync::HostFireCount() < g.fires + 1) {
                if (Timed(kEffectBoundMs)) Bad(host, "the host's watch committed no fire of the bound event");
                return false;
            }
            UE_LOGI("%s host M: the bound key fired %s once, on the game thread", kTag, ev);
        } else {
            if (g_nResults <= g.resultIdx) {
                if (Timed(kEffectBoundMs)) Bad(host, "the host never answered the bound key's request");
                return false;
            }
            if (g_results[g.resultIdx].reason != static_cast<uint8_t>(CheatReason::Ok)) {
                Fail(host, "the host answered the bound key's request " + std::to_string(g_results[g.resultIdx].reason) + ", not Ok");
                return false;
            }
            UE_LOGI("%s client M: the bound key's request for %s was run by the host (Ok)", kTag, ev);
        }
        g.sent = false;
        g.stage = host ? kPostKey : kCaptureStory;
        g.stepAt = Now();
        return false;
    }
    case kPostKey:
        // A surface of ours that is up keeps every key by design, and then the post would say nothing.
        if (ui::imgui_overlay::HoldsInput() || ui::native_surface::ModalShown() || ui::pause_menu_state::IsPauseMenuOpen()) {
            if (Timed(kSyncBoundMs)) Bad(host, "a surface held input, so the bound key could not be posted");
            return false;
        }
        // The window's press is matched with the keyboard's own modifiers, and the bind has none.
        if (::GetKeyState(VK_CONTROL) < 0 || ::GetKeyState(VK_SHIFT) < 0 || ::GetKeyState(VK_MENU) < 0) {
            if (Timed(kSyncBoundMs)) Bad(host, "Ctrl, Shift or Alt was held on the keyboard, so the bound key could not be posted");
            return false;
        }
        g.fires = coop::event_fire_sync::HostFireCount();
        Rebase();
        CP::WatchDrillPost(kFreeKey);
        if (!GW::PostKeyPress(kFreeKey)) { Bad(host, "the game window was not found to post the bound key to"); return false; }
        g.stage = kWaitPost;
        g.stepAt = Now();
        return false;
    case kWaitPost:
        if (st.postMet == g.postBase[0]) {
            if (Timed(kEffectBoundMs)) Bad(host, "the window filter never met the posted key");
            return false;
        }
        if (st.postTaken == g.postBase[1]) { Fail(host, "the window filter met the bound key and let it go by"); return false; }
        if (st.firedOffGameThread > g.bindBase[3]) { Fail(host, "the posted key's event was fired off the game thread"); return false; }
        if (st.fired > g.bindBase[2] + 1) { Fail(host, "one posted press fired the event " + std::to_string(st.fired - g.bindBase[2]) + " times"); return false; }
        if (st.fired == g.bindBase[2] || coop::event_fire_sync::HostFireCount() < g.fires + 1) {
            if (Timed(kEffectBoundMs)) Bad(host, "the host's watch committed no fire of the posted key's event");
            return false;
        }
        UE_LOGI("%s host M: the bound key posted to the game window fired %s once", kTag, ev);
        g.stage = kOpenModal;
        return false;
    case kOpenModal: {
        ND::Spec spec;
        spec.tag = kModalTag;
        spec.title = "Cheat drill";
        spec.body.push_back({"A dialog over the game; the bound key is posted behind it.", ND::Tone::Body});
        ND::Button back;
        back.label = "Close";
        back.role = ND::Role::Back;
        spec.buttons.push_back(std::move(back));
        ND::Open(std::move(spec));
        g.stage = kWaitModal;
        g.stepAt = Now();
        return false;
    }
    case kWaitModal:
        if (!ui::native_surface::ModalShown()) {
            if (Timed(kEffectBoundMs)) Bad(host, "the drill's dialog did not show");
            return false;
        }
        Rebase();
        if (!GW::PostKeyPress(kFreeKey)) { Bad(host, "the game window was not found to post the bound key to"); return false; }
        g.stage = kWaitModalPost;
        g.stepAt = Now();
        return false;
    case kWaitModalPost:
        if (st.postMet == g.postBase[0]) {
            if (Timed(kEffectBoundMs)) Bad(host, "the window filter never met the key posted behind the dialog");
            return false;
        }
        if (st.postTaken != g.postBase[1]) { Fail(host, "the window filter took the bound key with a dialog of ours up"); return false; }
        ND::Close(kModalTag);
        UE_LOGI("%s host M: the bound key posted with a dialog of ours up was not taken", kTag);
        g.stage = kCleanup;
        return false;
    case kCaptureStory:
        Rebase();
        if (!Capture(kStoryEvent, kStoryKey, coop::input::game_key_use::kCtrl)) { Fail(host, "the capture did not take the key it was handed"); return false; }
        g.stage = kWaitStory;
        g.stepAt = Now();
        return false;
    case kWaitStory:
        if (st.refused > g.bindBase[1]) { Fail(host, "Ctrl+F7, a key the game does not bind, was refused for the story event"); return false; }
        if (st.accepted <= g.bindBase[0]) {
            if (Timed(kEffectBoundMs)) Bad(host, "the game thread never took the key");
            return false;
        }
        g.stage = kPressStory;
        return false;
    case kPressStory:
        Rebase();
        if (Press(kStoryKey, coop::input::game_key_use::kCtrl)) { Fail(host, "a press of a key bound to the story event was taken by a client"); return false; }
        if (CP::ReadEventBindStats().fired != g.bindBase[2]) { Fail(host, "a press of a story event's key fired it for a client"); return false; }
        UE_LOGI("%s client M: the key bound to the story event %s was not taken", kTag, kStoryEvent);
        g.stage = kCleanup;
        return false;
    case kCleanup:
        CleanUp();
        if (!CP::EventBindText(ev).empty() || !CP::EventBindText(kStoryEvent).empty()) { Fail(host, "the binds were not cleared"); return false; }
        return true;
    }
    return false;
}

uint32_t Answered(CheatReason r) { return CH::AnsweredFor(1, r); }

}  // namespace

// Sub 0 the host's own half, 1 the client's bucket and go, 2 the wait for the client's line, 3 the judgement.
bool HostBindArm(coop::net::Session& s) {
    (void)s;
    switch (g.sub) {
    case 0:
        if (LocalHalf(true)) { g.sub = 1; g.stage = 0; g.sent = false; g.stepAt = Now(); }
        return false;
    case 1:
        // The arms before this one spent the sender's bucket: the client's press must meet a whole one.
        if (CH::RequestBucketFullAtMs(1) > coop::net::NowMs()) {
            if (Timed(kEffectBoundMs)) Invalid("host", "M: the client's request bucket never refilled");
            return false;
        }
        g.fires = coop::event_fire_sync::HostFireCount();
        g.answered[0] = Answered(CheatReason::Ok);
        g.answered[1] = Answered(CheatReason::Refused);
        DC::Say("cheatdrill M go");
        g.sub = 2;
        g.stepAt = Now();
        return false;
    case 2:
        if (Seen("cheatdrill M sent")) { g.sub = 3; g.stepAt = Now(); }
        else if (Timed(kSyncBoundMs)) Invalid("host", "M: the client never finished its keybind arm");
        return false;
    default: {
        const unsigned fires = coop::event_fire_sync::HostFireCount() - g.fires;
        if (fires > 1) { Verdict("host", false, "M: the client's one press ran " + std::to_string(fires) + " events on the host"); return false; }
        if (Answered(CheatReason::Refused) != g.answered[1]) {
            Verdict("host", false, "M: the host was asked for an event the client's keys must not send");
            return false;
        }
        if (fires < 1 || Answered(CheatReason::Ok) - g.answered[0] != 1) {
            if (Timed(kEffectBoundMs)) Invalid("host", "M: the client's bound key did not reach the host's watch once");
            return false;
        }
        UE_LOGI("%s host M: the client's bound key ran one event here (Ok x1), and no request for a story event came", kTag);
        return true;
    }
    }
}

bool ClientBindArm(coop::net::Session& s) {
    (void)s;
    if (g.sub == 0) {
        if (Seen("cheatdrill M go")) { g_nResults = 0; g.sub = 1; g.stage = 0; g.sent = false; g.stepAt = Now(); }
        else if (Timed(kSyncBoundMs)) ClientInvalid("M", "the host never said go");
        return false;
    }
    if (!LocalHalf(false)) return false;
    UE_LOGI("%s client M PASS", kTag);
    DC::Say("cheatdrill M sent");
    return true;
}

}  // namespace coop::dev::cheat_drill::detail
