// coop/dev/pause_players_drill_peers.cpp -- the Players page arms two peers run together, host and client: restore, volume,
// perm, right, sessionend, identity and look. The peers sequence themselves on the lobby chat lines of coop/dev/drill_chat.h
// and the host grants a permission through `mv user #<n> permission set ...` in the shape of command_drill_perm.cpp, taking
// it back on every end. See coop/dev/pause_players_drill.h.
//
//   restore    the host presses Restore on the client's row; the client's vitals refill, read at the receiver's own apply
//   volume     client: a drag sets the host's volume to the slider's rounded value; a rebind never writes; Mute sets 0, back,
//              and the card says "muted for you" and the row's value box stays collapsed (valuebox: the same script, its red leaves
//              the box as the game's own row shows it)
//   perm       client: a Teleport grant made mid-session shows the action buttons at the bits event
//   right      host: three presses of the client's cheats row give Allowed, Not allowed and unset, each answered in words; the red writes nothing
//   rightsaid  right's script; its red leaves the page the command's own reply
//   sessionend client (run with --rehost): the host's loss collapses the button, hands the switcher back, clears the code
//   identity   client (run with --rehost): the second life drops the old menu; its rows resolve
//   look       client: the host's row picked and a picture of the window; no judge

#include "pause_players_drill_detail.h"

#include "coop/cheats/cheat_rights.h"
#include "coop/commands/command_sync.h"
#include "coop/dev/drill_chat.h"
#include "coop/dev/restore_vitals.h"
#include "coop/permissions/grants_core.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/local_grants.h"
#include "coop/text/utf8_codec.h"
#include "coop/voice/voice_chat.h"
#include "ui/native_screen.h"
#include "ui/pause_players/pause_players.h"
#include "ui/pause_players/pause_players_dev.h"
#include "ui/pause_players/pause_players_model.h"
#include "ue_wrap/actors/vitals.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_state.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>

namespace coop::dev::pause_players_drill::detail {
namespace {

namespace RV  = coop::rig_verdict;
namespace PP  = ui::pause_players;
namespace Dev = ui::pause_players::dev;
namespace M   = ui::pause_players::model;
namespace CR  = coop::cheats::rights;
namespace CS  = coop::command_sync;
namespace DC  = coop::dev::drill_chat;
namespace G   = coop::permissions::grants;
namespace LG  = coop::session::local_grants;
namespace V   = ue_wrap::vitals;
namespace RVit = coop::dev::restore_vitals;

constexpr const char* kTpNode = "multivoid.tp";
constexpr const char* kDonePrefix = "Done: ";   // /mv's answer to a change it made

// The lines the peers say; no save can hold one.
constexpr const char* kRestoreLow = "[PPD] restore low";
constexpr const char* kPermOpen = "[PPD] perm open";
constexpr const char* kPermGranted = "[PPD] perm granted";
constexpr const char* kPermDone = "[PPD] perm done";

bool     g_granted = false;       // the host holds a grant it has not taken back
bool     g_decided = false;       // client, perm: the bits event has been judged
float    g_vol0 = 1.f;            // volume: the value before the drag
float    g_vol = 1.f;             // volume: the value the drag left
unsigned g_writes0 = 0;           // volume: the page's write count before a rebind
unsigned g_end0 = 0;              // sessionend: the session ends seen before the page was ready
void*    g_oldMenu = nullptr;     // identity: the menu of life 1, compared and logged, never dereferenced
unsigned g_drops0 = 0, g_built0 = 0;   // identity: the counters at the end of life 1

bool StartsWith(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

const M::Entry* RowAt(int rank, bool wantHost) {
    const M::Entry* e = M::At(rank);
    return (e && !e->isLocal && e->isHost == wantHost && !e->synthetic) ? e : nullptr;
}

// ---- restore: the host presses Restore on the client's row; the client's own vitals refill ----------------------------------

// Client: lower the sleep vital so a refill shows, then say so.
Res RestoreLower() {
    float v = 0.f;
    if (!V::Write(V::Field::Sleep, 10.f) || !V::Read(V::Field::Sleep, &v) || v > 20.f) {
        Invalid("the sleep vital could not be lowered");
        return Res::Wait;
    }
    return Res::Done;
}

// What the receiver's own apply left: read in the receiver, at the point the host's RestoreVitals has refilled the vitals (or, in
// the red, has been told to leave them), so the verdict is that event and no count of frames.
bool  g_restoreSeen = false;
bool  g_restoreRead = false;
float g_restoreSleep = 0.f;

void OnRestoreReceived() {
    g_restoreRead = V::Read(V::Field::Sleep, &g_restoreSleep);
    g_restoreSeen = true;
}

// Client: the observer on the receiver; the red makes the receiver skip the refill.
Res RestoreWatch() {
    g_restoreSeen = false;
    RVit::DevSkipApply(g_red);
    RVit::DevSetReceivedObserver(&OnRestoreReceived);
    return Res::Done;
}

Res RestoreJudge() {
    if (!g_restoreSeen) return Res::Wait;
    RVit::DevSetReceivedObserver(nullptr);
    RVit::DevSkipApply(false);
    if (!g_restoreRead) {
        Invalid("the sleep vital could not be read at the apply of the host's RestoreVitals");
    } else if (g_restoreSleep > 90.f) {
        FinishF(RV::Outcome::Pass, "the host's Restore on the client's row refilled its sleep (%.0f) at the receiver's apply",
                static_cast<double>(g_restoreSleep));
    } else {
        FinishF(RV::Outcome::Fail, "the client's sleep reads %.0f at the apply of the host's RestoreVitals",
                static_cast<double>(g_restoreSleep));
    }
    return Res::Wait;
}

// Host: pick the client's card once its row is world-ready.
Res PickClient() {
    const M::Entry* e = RowAt(1, false);
    if (!e || e->slot != 1 || !e->worldReady) return Res::Wait;
    if (Press(Dev::CardButton(1), "the client's card") == Res::Wait) return Res::Wait;
    if (M::PickedNo() != e->playerNo) {
        Fail("the press on the client's card did not pick the client");
        return Res::Wait;
    }
    return Res::Done;
}

// Host: the press. The red is the client's: its receiver leaves the vitals alone.
Res PressRestore() { return Press(Dev::BandButton(2), "the Restore button"); }

Res Complete() {
    EndQuiet("its part of the arm is done");
    return Res::Wait;
}

const Step kRestoreClient[] = {
    {"the world, its player, the pause menu and the page's watches", &Ready, kReadyBoundMs},
    {"the sleep vital to be lowered", &RestoreLower, kBoundMs},
    {"the receiver to be watched", &RestoreWatch, kBoundMs},
    {"its line to be said", &Say, kBoundMs, kRestoreLow, true},
    {"the host's RestoreVitals to arrive", &RestoreJudge, kPeerBoundMs, nullptr, true},
};
const Step kRestoreHost[] = {
    {"the world, its player, the pause menu and the page's watches", &Ready, kReadyBoundMs},
    {"the client's line that its vital is low", &WaitSeen, kPeerBoundMs, kRestoreLow, true},
    {"the player's Escape event", &Escape, kBoundMs},
    {"the pause menu to open with the Players button injected", &WaitMenu, kBoundMs},
    PP_OPENPAGE,
    {"the client's card to take a press", &PickClient, kBoundMs},
    {"the Restore button to take a press", &PressRestore, kBoundMs},
    {"the end", &Complete, kBoundMs, nullptr, true},
};

// ---- volume: a drag sets the host's volume as the client hears it; a rebind never writes ---------------------------------

// Client: the host's card.
Res PickHost() {
    const M::Entry* e = RowAt(0, true);
    if (!e) return Res::Wait;
    if (Press(Dev::CardButton(0), "the host's card") == Res::Wait) return Res::Wait;
    if (M::PickedNo() != e->playerNo) {
        Fail("the press on the host's card did not pick the host");
        return Res::Wait;
    }
    g_vol0 = coop::voice_chat::SlotVolume(0);
    return Res::Done;
}

// One widget's line of the account below: its pointer, live visibility and rect, as Slate reads them now.
void LogWidget(const char* what, void* w) {
    ue_wrap::FVector2D tl{}, sz{};
    const bool rect = w && ue_wrap::umg::WidgetScreenRect(w, tl, sz);
    const std::optional<uint8_t> vis = w ? ue_wrap::umg::WidgetVisibility(w) : std::nullopt;
    UE_LOGI("pause_players_drill: volume:   %-10s %p visibility %d rect %s %.0f,%.0f %.0fx%.0f", what, w, vis ? static_cast<int>(*vis) : -1,
            rect ? "read" : "unread", tl.X, tl.Y, sz.X, sz.Y);
}

// What the volume row stood in when it did not lay out: the details box, the sub-head, the row's box, the mute box, the game's row
// and its slider (a USlider: slider_v_flo is the control itself), and what the pick answered.
void VolumeWhy(const char* when) {
    Dev::VolumeView v;
    Dev::VolumeViewNow(v);
    UE_LOGW("pause_players_drill: volume: the slider row is not laid out (%s): pick has entry %d, slot %d, local %d, synthetic %d, voice target %d",
            when, v.haveEntry ? 1 : 0, v.slot, v.isLocal ? 1 : 0, v.synthetic ? 1 : 0, v.voiceTarget ? 1 : 0);
    LogWidget("details", v.box);
    LogWidget("voiceHead", v.voiceHead);
    LogWidget("volumeBox", v.volumeBox);
    LogWidget("muteBox", v.muteBox);
    LogWidget("row", v.row);
    LogWidget("slider", v.slider);
}

void VolumeWhyAtBound() { VolumeWhy("at the bound"); }

// The slider is laid out before it is aimed at: its rect at least 1 px each way and the same on two reads running. A wait past 2 s
// says why once (VolumeWhy), and so does the bound, which only says INVALID.
bool SliderRectOk(float* rect) {
    ue_wrap::FVector2D tl{}, sz{};
    void* const slider = Dev::VolumeSlider();
    if (!slider || !ue_wrap::umg::WidgetScreenRect(slider, tl, sz) || sz.X < 1.f || sz.Y < 1.f) return false;
    rect[0] = tl.X;
    rect[1] = tl.Y;
    rect[2] = sz.X;
    rect[3] = sz.Y;
    return true;
}

Res SliderLaidOut() {
    static float last[4] = {};
    static int same = 0;
    static bool said = false;
    float now[4] = {};
    if (!SliderRectOk(now)) {
        same = 0;
    } else {
        bool equal = last[2] > 0.f;
        for (int i = 0; i < 4; ++i) equal = equal && std::fabs(now[i] - last[i]) <= 0.5f;
        std::copy(now, now + 4, last);
        same = equal ? same + 1 : 0;
    }
    if (same >= 2) {
        UE_LOGI("pause_players_drill: volume: the slider is laid out: %.0f,%.0f %.0fx%.0f", now[0], now[1], now[2], now[3]);
        return Res::Done;
    }
    if (!said && ::GetTickCount64() - g_stepMs > 2000) {   // a diagnostic mark; the wait itself ends on the rect
        said = true;
        VolumeWhy("after 2 s");
    }
    return Res::Wait;
}

Res DragSlider() { return PressAt(Dev::VolumeSlider(), 0.75f, "the volume slider"); }

float Clamp2(float v) { return std::clamp(std::round(v * 100.f) / 100.f, 0.f, 2.f); }

// The drag's effect: SlotVolume(0) is the slider's own value rounded to two decimals and clamped to 0..2.
Res DragJudge() {
    float sv = 0.f;
    if (!Dev::SliderValue(sv)) {
        Invalid("the slider's value could not be read");
        return Res::Wait;
    }
    const float want = Clamp2(sv);
    if (std::fabs(want - g_vol0) < 0.005f) {
        Invalid("the drag did not move the slider off the volume it started at");
        return Res::Wait;
    }
    const float got = coop::voice_chat::SlotVolume(0);
    if (std::fabs(got - want) > 0.0005f) {
        FinishF(RV::Outcome::Fail, "the slider reads %.3f and the host's volume is %.3f, not %.2f",
                static_cast<double>(sv), static_cast<double>(got), static_cast<double>(want));
        return Res::Wait;
    }
    g_vol = got;
    return Res::Done;
}

// A rebind of the picked row, through the model's own entry and through a scroll, writes nothing: the write count is read
// before and after, so a write is a FAIL at the write.
Res RebindJudge() {
    g_writes0 = Dev::VolumeWrites();
    Dev::TouchRow(0);
    Dev::ScrollList(0.f);
    if (Dev::VolumeWrites() != g_writes0 || std::fabs(coop::voice_chat::SlotVolume(0) - g_vol) > 0.0005f) {
        FinishF(RV::Outcome::Fail, "a rebind wrote the volume (writes %u -> %u)", g_writes0, Dev::VolumeWrites());
        return Res::Wait;
    }
    return Res::Done;
}

Res PressMute() { return Press(Dev::MuteButton(), "the mute check"); }

Res MuteOnJudge() {
    if (coop::voice_chat::SlotVolume(0) != 0.f) {
        Fail("Mute did not set the host's volume to 0");
        return Res::Wait;
    }
    if (Dev::CardMic(0) != L"muted for you") {
        Fail("Mute set the volume to 0 and the host's card does not say 'muted for you'");
        return Res::Wait;
    }
    // The mute rebound the details through the game's own row (`upd`), which shows its value box again when left alone.
    Dev::VolumeView v;
    Dev::VolumeViewNow(v);
    const std::optional<uint8_t> vis = v.valueBox ? ue_wrap::umg::WidgetVisibility(v.valueBox) : std::nullopt;
    if (!vis) {
        Invalid("the volume row's value box could not be read");
    } else if (*vis != 1) {
        FinishF(RV::Outcome::Fail, "the volume row's value box reads visibility %d after a rebind, not collapsed", static_cast<int>(*vis));
    } else {
        return Res::Done;
    }
    return Res::Wait;
}

Res MuteOffJudge() {
    const float got = coop::voice_chat::SlotVolume(0);
    coop::voice_chat::SetSlotVolume(0, 1.f);   // the drill leaves the volume as it found it
    if (Dev::CardMic(0) == L"muted for you") {
        Fail("Mute pressed again restored the volume and the host's card still says 'muted for you'");
        return Res::Wait;
    }
    if (std::fabs(got - g_vol) > 0.0005f) {
        FinishF(RV::Outcome::Fail, "Mute pressed again set %.3f, not the remembered %.2f", static_cast<double>(got),
                static_cast<double>(g_vol));
        return Res::Wait;
    }
    Finish(RV::Outcome::Pass, "a drag set the host's volume to the slider's rounded value, a rebind wrote nothing, Mute set 0 "
                              "and back to the remembered value");
    return Res::Wait;
}

const Step kVolumeClient[] = {
    PP_PRE,
    PP_OPENPAGE,
    {"the host's card to take a press", &PickHost, kBoundMs},
    {"the slider row to be laid out", &SliderLaidOut, 30000, nullptr, false, &VolumeWhyAtBound},
    {"the slider to take a drag", &DragSlider, kBoundMs},
    {"the volume the drag set", &DragJudge, kBoundMs},
    {"a rebind of the picked row", &RebindJudge, kBoundMs},
    {"the mute check to take a press", &PressMute, kBoundMs},
    {"the volume Mute set", &MuteOnJudge, kBoundMs},
    {"the mute check to take a second press", &PressMute, kBoundMs},
    {"the volume the second press set", &MuteOffJudge, kBoundMs},
};

// ---- look: the page on the client with the host's row picked, for the lead's eyes ---------------------------------------------

// The details show once the slider row reads laid out; the picture is then given a few frames to reach the window. A row that never
// lays out is the picture's subject: after the bound of frames the shot is taken anyway.
Res LookSettle() {
    constexpr int kPresentFrames = 30;   // frames the window needs to show what the widgets hold
    constexpr int kGiveUpFrames = 300;
    static int shown = 0, waited = 0;
    float rect[4] = {};
    if (SliderRectOk(rect)) ++shown;
    return (shown >= kPresentFrames || ++waited >= kGiveUpFrames) ? Res::Done : Res::Wait;
}

Res LookShot() {
    if (!ShotNow(L"pause-players-look.png")) {
        Invalid("the game window could not be captured");
        return Res::Wait;
    }
    Finish(RV::Outcome::Pass, "the shot is written to coop-screenshots/pause-players-look.png (a measurement, not a judge)");
    return Res::Wait;
}

const Step kLookClient[] = {
    PP_PRE,
    PP_OPENPAGE,
    {"the host's card to take a press", &PickHost, kBoundMs},
    {"the details to show", &LookSettle, kBoundMs},
    {"the picture", &LookShot, kBoundMs},
};

// ---- perm: a grant mid-session shows the button with no rejoin, decided at the bits event ------------------------------------

void SendPermission(bool grant) {
    const std::string line = "mv user #" + std::to_string(coop::roster_ledger::Get(1).playerNo) +
                             (grant ? " permission set " : " permission unset ") + kTpNode + (grant ? " true" : "");
    UE_LOGI("pause_players_drill: %s: /%s", grant ? "grant" : "revoke", line.c_str());
    CS::Submit(line);
}

bool TpBit(uint32_t bits) { return ((bits >> static_cast<uint32_t>(G::Projected::Tp)) & 1u) != 0; }

// Every write of the projected bits this peer receives. The first with Teleport set is the event: the page's own observer ran
// before this one, so the band reads what the bits say, and a band with no button then is the FAIL.
void OnBitsEvent(uint32_t, uint32_t bits) {
    if (g_decided || !TpBit(bits)) return;
    g_decided = true;
    if (!Dev::BandAnyShown()) {
        Fail("the host granted Teleport and the page shows no action button at the bits event");
    } else {
        Finish(RV::Outcome::Pass, "a grant made mid-session showed the action buttons at the bits event, with no rejoin");
    }
    DC::Say(kPermDone);
}

// Client: with no grant the picked host row shows no button.
Res PermNone() {
    const M::Entry* e = RowAt(0, true);
    if (!e) return Res::Wait;
    if (Press(Dev::CardButton(0), "the host's card") == Res::Wait) return Res::Wait;
    if (Dev::BandAnyShown()) {
        Invalid("the client already holds a permission that shows action buttons");
        return Res::Wait;
    }
    if (!LG::AddBitsObserver(&OnBitsEvent)) {
        Invalid("the bits observer list is full");
        return Res::Wait;
    }
    g_decided = false;
    return Res::Done;
}

Res PermWait() { return Res::Wait; }   // the bits event decides; only the bound ends it otherwise

Res PermGrant() {
    CS::RemoveReplyObserver(&OnReply);
    CS::AddReplyObserver(&OnReply);
    g_replies = 0;
    g_granted = true;   // set before the reply: a run that ends now takes it back
    SendPermission(true);
    return Res::Done;
}

Res PermGrantReply() {
    if (g_replies == 0) return Res::Wait;
    if (!StartsWith(g_reply, kDonePrefix) && g_reply != "No change.") {
        Invalid("/mv did not confirm the grant");
        return Res::Wait;
    }
    return Res::Done;
}

Res PermRevoke() {
    g_replies = 0;
    SendPermission(false);
    g_granted = false;
    return Res::Done;
}

Res PermRevokeReply() { return g_replies == 0 ? Res::Wait : Res::Done; }

const Step kPermClient[] = {
    PP_PRE,
    PP_OPENPAGE,
    {"the host's card, and no button on it", &PermNone, kBoundMs},
    {"its line to be said", &Say, kBoundMs, kPermOpen, true},
    {"the bits event of the grant", &PermWait, kPeerBoundMs, nullptr, true},
};
const Step kPermHost[] = {
    {"the world, its player, the pause menu and the page's watches", &Ready, kReadyBoundMs},
    {"the client's line that its page is open", &WaitSeen, kPeerBoundMs, kPermOpen, true},
    {"the grant to be sent", &PermGrant, kBoundMs},
    {"/mv's answer to the grant", &PermGrantReply, kBoundMs, nullptr, true},
    {"its line to be said", &Say, kBoundMs, kPermGranted, true},
    {"the client's verdict line", &WaitSeen, kPeerBoundMs, kPermDone, true},
    {"the revoke to be sent", &PermRevoke, kBoundMs, nullptr, true},
    {"/mv's answer to the revoke", &PermRevokeReply, kBoundMs, nullptr, true},
    {"the end", &Complete, kBoundMs, nullptr, true},
};

// ---- right: the host presses the row for one player's cheats through its three answers --------------------------------------

constexpr const char* kRightIn = "[PPD] right in";

bool g_rightTouched = false;           // the arm presses the row: every end takes the client's entry back
std::optional<unsigned> g_frame0;      // the page's frame count when the wait for its next one began

// True at the first pause frame the shown page runs after this was first asked: the row repaints on such a frame
// (RightFollow), and the window presents it before the next.
bool PageFramePassed() {
    if (!g_frame0) g_frame0 = Dev::Seen().frames;
    if (Dev::Seen().frames == *g_frame0) return false;
    g_frame0.reset();
    return true;
}

const char* EntryName(G::OwnAnswer a) {
    return a == G::OwnAnswer::Allowed ? "Allowed" : a == G::OwnAnswer::Denied ? "Denied" : "Unset";
}

// The command the page sends for "As in Settings".
void TakeBackRight() {
    const std::string line = "mv user #" + std::to_string(coop::roster_ledger::Get(1).playerNo) + " permission unset " +
                             G::kProjected[static_cast<size_t>(G::Projected::Cheats)].node;
    UE_LOGI("pause_players_drill: right: /%s", line.c_str());
    CS::Submit(line);
}

Res RightStart() {
    CR::PlayerRight r;
    if (!CR::ReadPlayerRight(1, r)) {
        Invalid("the client's cheats entry could not be read");
    } else if (r.entry != G::OwnAnswer::Unset) {
        FinishF(RV::Outcome::Invalid, "a leftover entry: the client's cheats entry reads %s before any press", EntryName(r.entry));
    } else if (!Dev::RightButton()) {
        Fail("the client's card is picked and the row for its cheats is not shown");
    } else {
        g_rightTouched = true;
        return Res::Done;
    }
    return Res::Wait;
}

Res PressRight() { return Press(Dev::RightButton(), "the row for a player's cheats"); }

// A press is judged at the first page frame after its click: the command the click sent ran before this step (the task queue
// keeps its order), and the page repaints the row on that frame, not at the command's reply. Arg() is the press's number.
Res RightJudge() {
    if (!PageFramePassed()) return Res::Wait;
    const int press = Arg()[0] - '0';
    const G::OwnAnswer wantEntry = press == 1 ? G::OwnAnswer::Allowed : press == 2 ? G::OwnAnswer::Denied : G::OwnAnswer::Unset;
    const std::wstring wantText = Dev::RightAnswer(wantEntry);
    CR::PlayerRight r;
    if (!CR::ReadPlayerRight(1, r)) {
        Invalid("the client's cheats entry could not be read");
        return Res::Wait;
    }
    const std::wstring label = Dev::RightLabel();
    if (r.entry != wantEntry || label.rfind(wantText, 0) != 0) {
        FinishF(RV::Outcome::Fail, "press %d: the client's entry reads %s and the button '%ls', not %s and '%ls'", press,
                EntryName(r.entry), label.c_str(), EntryName(wantEntry), wantText.c_str());
        return Res::Wait;
    }
    const std::wstring said = Dev::ReplyLine();
    const std::wstring nick = coop::roster_ledger::DisplayName(1);
    if (nick.empty() || said.find(nick) == std::wstring::npos || said.find(L"/mv") != std::wstring::npos) {
        FinishF(RV::Outcome::Fail, "press %d: the page answers '%ls', not in words about '%ls'", press, said.c_str(), nick.c_str());
        return Res::Wait;
    }
    UE_LOGI("pause_players_drill: right: press %d is answered '%s'", press, ue_wrap::log::Text(coop::text::ToUtf8(said)).c_str());
    if (press < 3) return Res::Done;
    Finish(RV::Outcome::Pass, "three presses took the client's cheats entry to Allowed, Denied and Unset, the button said each and "
                              "the page answered each in words");
    return Res::Wait;
}

// The picture of the first answer, a page frame after its repaint; for the lead's eyes, no part of the verdict.
Res RightShot() {
    if (!PageFramePassed()) return Res::Wait;
    ShotNow(L"pause_players_right.png");
    return Res::Done;
}

const Step kRightClient[] = {
    {"the world, its player, the pause menu and the page's watches", &Ready, kReadyBoundMs},
    {"its line to be said", &Say, kBoundMs, kRightIn, true},
};
const Step kRightHost[] = {
    {"the world, its player, the pause menu and the page's watches", &Ready, kReadyBoundMs},
    {"the client's line that it is in the game", &WaitSeen, kPeerBoundMs, kRightIn, true},
    {"the player's Escape event", &Escape, kBoundMs},
    {"the pause menu to open with the Players button injected", &WaitMenu, kBoundMs},
    PP_OPENPAGE,
    {"the client's card to take a press", &PickClient, kBoundMs},
    {"the row's button, and no entry on the client", &RightStart, kBoundMs},
    {"the row to take the first press", &PressRight, kBoundMs},
    {"the answer of the first press", &RightJudge, kBoundMs, "1"},
    {"the picture", &RightShot, kBoundMs},
    {"the row to take the second press", &PressRight, kBoundMs},
    {"the answer of the second press", &RightJudge, kBoundMs, "2"},
    {"the row to take the third press", &PressRight, kBoundMs},
    {"the answer of the third press", &RightJudge, kBoundMs, "3"},
};

// ---- sessionend: the host's loss closes the page, hands the switcher back and clears the code, decided at the end ----------

// Client: the page is open and a join code stored; this line is what the rig's --rehost-marker waits on.
Res EndArm() {
    PP::JoinCodeView v;
    v.state = PP::CodeState::Code;
    v.code = kTestCode;
    PP::SetJoinCode(v);
    g_end0 = Dev::LastEnd().count;
    UE_LOGI("pause_players_drill: sessionend READY: the page is open and a code is stored");
    return Res::Done;
}

Res EndJudge() {
    const Dev::EndView& e = Dev::LastEnd();
    if (e.count == g_end0) return Res::Wait;
    if (e.switcherIndex < 0) {
        Invalid("the menu's switcher could not be read at the session end");
        return Res::Wait;
    }
    if (e.buttonOn || e.pageShown || e.switcherIndex == e.pageIndex || e.codeState != 0) {
        FinishF(RV::Outcome::Fail, "at the session end: button shown %d, page shown %d, switcher on the page %d, code state %d",
                e.buttonOn ? 1 : 0, e.pageShown ? 1 : 0, e.switcherIndex == e.pageIndex ? 1 : 0, e.codeState);
        return Res::Wait;
    }
    Finish(RV::Outcome::Pass, "at the session end the button collapsed, the switcher was handed back and the code store cleared");
    return Res::Wait;
}

const Step kEndClient[] = {
    PP_PRE,
    PP_OPENPAGE,
    {"the code to be stored", &EndArm, kBoundMs},
    {"the session end", &EndJudge, kPeerBoundMs, nullptr, true},
};

// ---- identity: the menu of life 2 is not the menu of life 1 -------------------------------------------------------------------

Res IdLife1() {
    g_oldMenu = Menu();
    g_drops0 = Dev::Seen().menuDrops;
    g_built0 = Dev::Seen().built;
    UE_LOGI("pause_players_drill: identity LIFE1 DONE: the page holds menu=%p, %u build(s)", g_oldMenu, g_built0);
    return Res::Done;
}

// After the host's loss the client flees to the menu and joins again in the same process.
Res IdWaitLife2() {
    if (g_joined < 2 || !Menu() || !Dev::WatchesLive()) return Res::Wait;
    g_enter0 = Dev::Seen().enter;
    return Res::Done;
}

// Decided at the second enterPause, before any later leg: the page must have dropped the old menu by now, and a page that held
// the dead menu's widgets is not asked to open on them.
Res IdJudge() {
    UE_LOGI("pause_players_drill: identity: the old menu=%p, the new menu=%p", g_oldMenu, Menu());
    if (Menu() == g_oldMenu) {
        Invalid("the second life holds the same menu pointer as the first: nothing to tell apart");
        return Res::Wait;
    }
    if (Dev::Seen().menuDrops == g_drops0) {
        Fail("the page held the old menu's widgets into the second life: it dropped no menu at the second enterPause");
        return Res::Wait;
    }
    return Res::Done;
}

// The page is open on the new menu: it built again and its rows resolve to live widgets.
Res IdRows() {
    if (Dev::Seen().built == g_built0 || Dev::LiveCards() <= 0 || !Dev::CardButton(0)) {
        FinishF(RV::Outcome::Fail, "the second life's page has %u build(s) (life 1 had %u), %d live cards", Dev::Seen().built,
                g_built0, Dev::LiveCards());
        return Res::Wait;
    }
    Finish(RV::Outcome::Pass, "the second life dropped the old menu, built a new page and its rows resolve");
    return Res::Wait;
}

const Step kIdClient[] = {
    PP_PRE,
    PP_OPENPAGE,
    {"life 1 to be recorded", &IdLife1, kBoundMs},
    {"the second join", &IdWaitLife2, kPeerBoundMs, nullptr, true},
    {"the player's Escape event", &Escape, kBoundMs},
    {"the pause menu to open with the Players button injected", &WaitMenu, kBoundMs},
    {"the identity of the new menu", &IdJudge, kBoundMs},
    PP_OPENPAGE,
    {"the second life's rows", &IdRows, kBoundMs},
};

template <size_t N>
Script Of(const Step (&steps)[N]) {
    return {steps, N};
}

}  // namespace

Script PeerScript(const std::string& arm, bool host) {
    if (arm == "restore") return host ? Of(kRestoreHost) : Of(kRestoreClient);
    if (arm == "perm") return host ? Of(kPermHost) : Of(kPermClient);
    if (arm == "right" || arm == "rightsaid") return host ? Of(kRightHost) : Of(kRightClient);
    if (arm == "admin") return AdminScript(arm, host);
    if (host) return {};
    if (arm == "volume" || arm == "valuebox") return Of(kVolumeClient);
    if (arm == "look") return Of(kLookClient);
    if (arm == "sessionend") return Of(kEndClient);
    if (arm == "identity") return Of(kIdClient);
    return {};
}

void PeersCleanup() {
    if (g_granted) {
        SendPermission(false);
        g_granted = false;
    }
    if (g_rightTouched) {
        TakeBackRight();
        g_rightTouched = false;
    }
    AdminCleanup();
    CheatsCleanup();
    CS::RemoveReplyObserver(&OnReply);
    RVit::DevSetReceivedObserver(nullptr);
    RVit::DevSkipApply(false);
}

}  // namespace coop::dev::pause_players_drill::detail
