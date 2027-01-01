// harness/pump.cpp -- see harness/pump.h.

#include "harness/pump.h"

#include "coop/cheats/cheat_told.h"
#include "coop/comms/chat_feed.h"
#include "coop/comms/ping.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/notice/hint_feed.h"
#include "coop/props/constraint_ties.h"
#include "coop/props/prop_key_index.h"
#include "coop/dev/bug_report_drill.h"
#include "coop/dev/class_index_parity.h"
#include "coop/dev/class_lifetime_probe.h"
#include "coop/dev/class_load_probe.h"
#include "coop/dev/class_ready_drill.h"
#include "coop/dev/buildmark_drill.h"
#include "coop/dev/pause_players_drill.h"
#include "coop/dev/hint_feed_drill.h"
#include "coop/dev/mods_drill.h"
#include "coop/dev/hint_row_probe.h"
#include "coop/dev/netstats_drill.h"
#include "coop/dev/solo_trip_drill.h"
#include "coop/dev/guest_sets_drill.h"
#include "coop/dev/picture_drill_line.h"
#include "coop/dev/voice_lines_drill.h"
#include "coop/dev/signal_module_drill.h"
#include "coop/dev/walkie_away_drill.h"
#include "coop/dev/far_double_drill.h"
#include "coop/dev/radio_haunt_drill.h"
#include "coop/dev/walkie_battery_drill.h"
#include "coop/dev/walkie_drill.h"
#include "coop/dev/walkie_pair_drill.h"
#include "coop/dev/hurt_tint_drill.h"
#include "coop/dev/ping_drill.h"
#include "coop/dev/voice_key_drill.h"
#include "coop/dev/noise_drill.h"
#include "coop/dev/ping_perf.h"
#include "coop/dev/perf_probe.h"
#include "coop/dev/host_tools_drill.h"
#include "coop/dev/keys_drill.h"
#include "coop/dev/world_rules_drill.h"
#include "coop/dev/content_button_drill.h"
#include "coop/dev/nameplate_probe.h"
#include "coop/dev/skin_thumb_probe.h"
#include "coop/dev/skin_list_drill.h"
#include "coop/element/class_load_wait.h"
#include "coop/session/world_load_episode.h"
#include "coop/skin_file/skin_maker.h"
#include "ue_wrap/core/class_resolve.h"
#include "ue_wrap/engine/font_letters.h"
#include "coop/dev/init_seam_probe.h"
#include "coop/dev/rig_asset_folder.h"
#include "coop/dev/key_parity_probe.h"
#include "coop/dev/world_kind_probe.h"
#include "coop/dev/hs_drill.h"
#include "coop/dev/mannequin_drill.h"
#include "coop/dev/object_labels_drill.h"
#include "coop/dev/object_overlay.h"
#include "coop/dev/function_lookup_parity.h"
#include "coop/dev/join_abort_drill.h"
#include "coop/dev/join_cover_drill.h"
#include "coop/dev/join_minimized_drill.h"
#include "coop/dev/join_resend_drill.h"
#include "coop/dev/language_drill.h"
#include "coop/dev/language_probe.h"
#include "coop/dev/mod_settings_drill.h"
#include "coop/dev/mute_drill.h"
#include "coop/dev/radio_rule_drill.h"
#include "coop/dev/turn_on_drill.h"
#include "coop/dev/widget_event_probe.h"
#include "coop/dev/world_singleton_parity.h"
#include "coop/input/game_window_proc.h"
#include "coop/input/input_owner.h"
#include "coop/items/signal_module.h"
#include "coop/items/walkie_item.h"
#include "coop/player/death_revive.h"
#include "coop/player/nameplate.h"
#include "coop/player/profile_world_saves.h"
#include "coop/player/revive_protection.h"
#include "coop/player/leave_in_event.h"
#include "coop/player/run_end_travel.h"
#include "coop/player/skin_effects.h"
#include "coop/player/vidcam_hint.h"
#include "coop/save/new_save_forget.h"
#include "coop/session/host_intent.h"
#include "coop/session/frame_step.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"
#include "coop/session/shutdown.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ui/chat/chat_bar.h"
#include "ui/chat/chat_lines.h"
#include "ui/event_binds.h"
#include "ui/host_tools/host_tools_window.h"
#include "ui/join_cover.h"
#include "ui/mod_settings/mod_settings.h"
#include "ui/nameplate_widget.h"
#include "ui/net_stats_panel.h"
#include "ui/object_labels.h"
#include "ui/ping_marks.h"
#include "ui/voice_lines.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <mutex>

namespace harness::pump {
namespace {

// The session this pump ticks and the play loop's body, handed over at boot rather than reached for:
// the pump is a leaf, and a module that calls up into the lifecycle driver that calls it is a cycle
// nothing needs.
std::atomic<coop::net::Session*> g_session{nullptr};
PlayBody g_play = nullptr;  // written before the callback is registered

std::atomic<Phase> g_phase{Phase::Off};
std::mutex         g_body;           // held by the callback while a body runs
bool               g_scopeHolds = false;  // [dev] red: the outermost scope keeps g_body
bool               g_frameStepOff = false;  // [dev] red: a frame without a tick does nothing
int                g_openScopes = 0;      // timeline thread: the red's open scopes

// The barrier of a phase change: taken and let go at once, so a body now running has ended.
void WaitForBody() { const std::lock_guard<std::mutex> lock(g_body); }

// A phase change asked on the game thread is refused its wait: inside the frame's body that wait is for the body's own
// lock. The caller has stored the phase, the place is named in the log, and nothing is waited for or held.
bool RefusedOnGameThread(const char* place) {
    if (!ue_wrap::game_thread::IsGameThread()) return false;
    UE_LOGE("pump: %s was asked on the game thread -- the phase is stored, the frame's body is not waited for", place);
    return true;
}

// The session tick's pace, at most sixty a second whatever the frame rate. A frame takes a slot when it lies nearer
// to it than the next frame would, so sixty frames a second give sixty ticks. At most one slot is carried, so a
// stall ends in one tick and at most one more at the next frame, never a run of them. Game thread.
bool PaceDue() {
    constexpr double kPeriod = 1.0 / 60.0;
    static LARGE_INTEGER s_freq{}, s_last{};
    static double s_acc = 0.0;
    LARGE_INTEGER now{};
    ::QueryPerformanceCounter(&now);
    if (!s_freq.QuadPart) {
        ::QueryPerformanceFrequency(&s_freq);
        s_last = now;
    }
    const double dt = static_cast<double>(now.QuadPart - s_last.QuadPart) / static_cast<double>(s_freq.QuadPart);
    s_last = now;
    s_acc += dt;
    const bool due = s_acc + dt / 2 >= kPeriod;
    if (due) s_acc -= kPeriod;
    if (s_acc > kPeriod) s_acc = kPeriod;
    return due;
}

// A frame without a tick, in the play phase: what is shown is moved, and the plates and the ping marks are moved over
// it, in the order the tick and its tail run them. Nothing is built, read for their look or counted.
void StepBetweenTicks(coop::net::Session& s) {
    const coop::dev::perf_probe::Scope perf(coop::dev::perf_probe::Bucket::FrameStep);
    coop::frame_step::Run(s);
    coop::ping::ProjectMarks();
    coop::nameplate::PlaceShown();
    ui::nameplate_widget::Place();
    ui::ping_marks::Place();
}

// The frame's callback: the tick when one is due, else the step between two ticks. It tries the body's mutex, so a
// phase change under way skips the frame, and reads the phase under it.
void OnFrame() {
    const bool due = PaceDue();
    const std::unique_lock<std::mutex> body(g_body, std::try_to_lock);
    if (!body.owns_lock()) return;
    coop::net::Session* const s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    if (!due) {
        if (!g_frameStepOff && g_phase.load(std::memory_order_acquire) == Phase::Play) StepBetweenTicks(*s);
        return;
    }
    switch (g_phase.load(std::memory_order_acquire)) {
    case Phase::Off:
        return;
    case Phase::Menu:
        coop::net_pump::Tick(*s);
        TickFrameTail();
        return;
    case Phase::Play:
        if (g_play) g_play(*s);
        return;
    }
}

// The shutdown hooks, run every tick regardless of possession and idempotent: the window title
// must work before the local player exists. The
// run-ending seam is registered here unconditionally rather than lazily from the pump: registered
// only while a session runs, the single-player guarantee would rest on the watch's absence rather
// than on the seam's own session test, and a negative-control run would grade a watch that was
// never there.
void TickShutdownHooks() {
    coop::net::Session* s = g_session.load(std::memory_order_acquire);
    if (!s) return;
    coop::shutdown::UpdateWindowTitle();
    coop::shutdown::WatchGameQuit();
    coop::death_revive::Install(s);
    coop::revive_protection::Install();
    coop::player::run_end_travel::Install(s);
    coop::player::leave_in_event::Install(s);
}

// Republishes "does the game own typed text" on two cadences (coop/input/input_owner.h): the cheap
// path at ~10 Hz, the scan of every widget at ~1 Hz. Driven from the frame tail, so it runs at the
// menu and in a world alike with no present involved; the tail runs on the game thread, which is
// where the tick's UFunction calls belong. Game thread only, so plain state.
void TickInputOwner() {
    static ULONGLONG sNextFast = 0, sNextFull = 0;
    const ULONGLONG now = ::GetTickCount64();
    if (now < sNextFast) return;
    const bool full = now >= sNextFull;
    if (full) sNextFull = now + 1000;
    sNextFast = now + 100;
    coop::input::input_owner::TickGameThread(full);
}

}  // namespace

void Start(coop::net::Session* session, PlayBody play) {
    g_scopeHolds = coop::config::ResolveFlag(::coop::config_registry::rows::phase_scope_held);
    if (g_scopeHolds)
        UE_LOGW("pump: RED ARM phase_scope_held -- the outermost quiet scope keeps the frame's tick out");
    g_frameStepOff = coop::config::ResolveFlag(::coop::config_registry::rows::frame_step_off);
    if (g_frameStepOff) UE_LOGW("pump: RED ARM frame_step_off -- a frame without a tick moves nothing");
    g_play = play;
    g_session.store(session, std::memory_order_release);
    ue_wrap::game_thread::SetFrameCallback(&OnFrame);
}

void SetPhase(Phase phase) {
    g_phase.store(phase, std::memory_order_release);
    if (RefusedOnGameThread("SetPhase")) return;
    WaitForBody();
}

PhaseScope::PhaseScope(Phase phase) : found_(g_phase.exchange(phase, std::memory_order_acq_rel)) {
    if (RefusedOnGameThread("PhaseScope's opening")) return;
    if (!g_scopeHolds) {
        WaitForBody();
        return;
    }
    if (g_openScopes++ == 0) g_body.lock();
}

PhaseScope::~PhaseScope() {
    g_phase.store(found_, std::memory_order_release);
    if (RefusedOnGameThread("PhaseScope's end")) return;
    if (!g_scopeHolds) {
        WaitForBody();
        return;
    }
    if (--g_openScopes == 0) g_body.unlock();
}

void TickFrameTail() {
    // The class loads' per-tick budget starts anew, and the spawns waiting on a load run again. A load that runs while the
    // game replays its save is counted and said (the measurement the budgeted loader's policy waits on).
    static const bool sReplayProbe =
        (ue_wrap::class_resolve::SetReplayProbe(&coop::world_load_episode::InEpisode), true);
    (void)sReplayProbe;
    ue_wrap::class_resolve::Tick();
    coop::element::class_load_wait::Tick();
    // The letters the game's fonts lack, written into each once the object index has listed it as loaded; the reset that
    // follows a write makes Slate read the font again, whatever was drawn before.
    static const bool sLettersOff = coop::config::ResolveFlag(coop::config_registry::rows::font_letters_off);  // [dev] red
    if (!sLettersOff) ue_wrap::font_letters::Tick();
    // Self-clearing and cheap when idle: an empty nameplate snapshot takes the plates down at the menu.
    coop::ping::Update();   // before the plates, so the ui reads this tick's marks
    coop::nameplate::Update();
    ui::nameplate_widget::Tick();   // the plates on the viewport follow the snapshot just published
    ui::net_stats_panel::Tick(g_session.load(std::memory_order_acquire));   // the network lines, when something moved
    coop::dev::picture_drill_line::Tick(g_session.load(std::memory_order_acquire));   // [dev] right after that tick (a no-op when off)
    ui::voice_lines::Tick(g_session.load(std::memory_order_acquire));   // the voice lines, when who speaks moved
    ui::ping_marks::Tick();   // the marks this tick's ping update projected
    coop::vidcam_hint::Install();  // the watch on the video camera's overlay: a recording's start says how it stops
    coop::dev::object_overlay::Update();
    ui::object_labels::Tick();   // the labels on the viewport follow the snapshot just published
    coop::dev::object_labels_drill::Tick();   // [dev] after the labels' own tick (a no-op when off)
    coop::chat_feed::Tick();
    ui::chat_bar::Tick();     // the typing bar gives way to the pause menu
    ui::chat_lines::Tick();   // the chat's lines follow the store just ticked
    coop::cheats::cheat_told::Tick();   // the guests' cheat runs that went quiet, told before the feed's own tick
    coop::player::run_end_travel::SayOwedLine();   // a host alone's closed server, told in the world he arrives in
    coop::hint_feed::Tick();   // the rows our system lines wait in, for the game's hint feed
    coop::dev::hint_feed_drill::Tick();   // [dev] the hint feed drill, after the feed's own tick (a no-op when off)
    coop::dev::mods_drill::Tick();   // [dev] the other-mods drill, after the feed's own tick (a no-op when off)
    coop::dev::hint_row_probe::Tick();   // [dev] where each row of the game's hint feed stands (a no-op when off)
    coop::dev::netstats_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] after the stats lines' own tick (a no-op when off)
    coop::dev::solo_trip_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] after the owed line's own turn (a no-op when off)
    coop::dev::guest_sets_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] a latched read when off
    coop::dev::voice_lines_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] after the voice lines own tick (a no-op when off)
    coop::dev::hurt_tint_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] after the puppets' own drive (a no-op when off)
    coop::dev::ping_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] after the marks' own tick (a no-op when off)
    coop::dev::signal_module_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] a no-op when off
    coop::dev::walkie_pair_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] a no-op when off
    coop::dev::walkie_away_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] a no-op when off
    coop::dev::radio_haunt_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] a no-op when off
    coop::dev::far_double_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] a no-op when off
    coop::dev::walkie_battery_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] a no-op when off
    coop::dev::walkie_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] a no-op when off
    coop::dev::voice_key_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] a no-op when off
    coop::dev::noise_drill::Tick();   // [dev] the microphone's noise drill, no session needed (a no-op when off)
    coop::dev::ping_perf::Tick(g_session.load(std::memory_order_acquire));   // [dev] a no-op when off
    coop::dev::bug_report_drill::TickFrame(g_session.load(std::memory_order_acquire));   // [dev] the names arm, at the menu too
    // The prop key index's watches' names, driven to resolve (the install itself is harness::Start's first
    // game-thread task); a latched read after that.
    coop::prop_key_index::Install();
    coop::walkie_item::Install();   // our item's rows and its switch; a latched read once both are in
    coop::signal_module::Install();   // the towers' signal module; the same
    // The host intent's watches (lib_C::loadLevel, the slot screen's version panel) and its world edges, once the script gate is
    // installed: before any Play, since a hosted Play is armed at the menu with no session; a latched read after that.
    coop::host_intent::Install();
    // The save the game's New game creates forgets the profiles a deleted save of its name left: the observers on the slot screen's
    // create-confirm, once its class is loaded; a latched read after that.
    coop::new_save_forget::Install();
    // The guests' stored inventories, in the menu and in a world, with or without a session: the save seams until they
    // stand, a new world's set, what did not reach a saved file. A latched read and an object compare after that.
    coop::profile_world_saves::Tick();
    // The constraint ties' two patches: tried each second until both are on (the class and the script gate's table
    // may not be ready at the first try), a latched read after that.
    coop::constraint_ties::Install();
    // [dev] The lookup parity probes, once per world, the menu's included: the singleton probe, since a
    // lookup that outlived the world it came from would show there, and the function-list probe, since
    // a class the menu loads is judged too; each a latched read when off.
    coop::dev::world_singleton_parity::Tick();
    coop::dev::function_lookup_parity::Tick();
    // [dev] The index's answers to the class finders against the walk, twice after the world is ready; a latched
    // read when off.
    coop::dev::class_index_parity::Tick();
    // [dev] Whether a class and its functions outlive the world that loaded them; a latched read when off.
    coop::dev::class_lifetime_probe::Tick();
    // [dev] When each class was listed, read loaded, and met its default object and first instance, from the first tick to a world;
    // a latched read when off.
    coop::dev::class_load_probe::Tick();
    // [dev] The class-ready drill's travel arm, after the session it began in has ended; a latched read when off.
    coop::dev::class_ready_drill::OnFrameTail();
    // [dev] What a native nameplate draws and costs (a measure beside the plate), at the menu or in a world; a latched
    // enum read when off.
    coop::dev::nameplate_probe::Tick();
    // [dev] The skin thumbnail probe's main-menu arm (the world arms run on the session tick); a latched enum read when off.
    coop::dev::skin_thumb_probe::TickMenu();
    // [dev] The skin list drill, at the main menu; a latched read when its row is empty.
    coop::dev::skin_list_drill::Tick();
    // [dev] Every keyed Init body the script gate sees; a latched read when off.
    coop::dev::init_seam_probe::Tick();
    // [dev] The rig's asset folder written after each of the game's two copies of it (a gamemode's begin play, lib_C::setSettings); a latched read when the row is unset.
    coop::dev::rig_asset_folder::Tick();
    // [dev] Each world's game mode, read after its begin play (what the mod's world kinds make of a map that is not an untitled
    // one); a latched read when the row is off.
    coop::dev::world_kind_probe::Tick();
    // [dev] The host-start probe: the game's own Start game, Story and Play pressed from the main menu, measured; a latched read
    // when the row is off.
    coop::dev::hs_drill::Tick();
    // [dev] A key index fed only at the key writes, and the one we keep, against the world; a latched read
    // when off.
    coop::dev::key_parity_probe::Tick();
    // [dev] The walking mannequin's spawn sequence, in session or not; a single atomic read when idle.
    coop::dev::mannequin_drill::TickFrame();
    // The join's cover: raised, written, faded and dropped here (this tail runs in the join's waits and the play
    // loop alike); it returns at once while no join asks for one. Before the drills, which read it.
    ui::join_cover::Tick();
    // [dev] The join-abort proof presses Cancel mid-join here (this tail runs in the join's waits and
    // the play loop alike, so it catches any abort window) and notes the rejoin's world-ready; a
    // single enum read when off.
    coop::dev::join_abort_drill::OnFrameTail(g_session.load(std::memory_order_acquire));
    // [dev] The minimized-window join proof minimizes the window at boot, judges at the first tick after the join
    // completed and restores it; a single flag read when off.
    coop::dev::join_minimized_drill::OnFrameTail();
    // [dev] The join cover proof joins from the open browser and judges every frame until `joined`; a single enum
    // read when off.
    coop::dev::join_cover_drill::OnFrameTail();
    // [dev] The second-world proof: a client in the game has the host's world sent again and presses Escape on its
    // cover; a single enum read when off.
    coop::dev::join_resend_drill::OnFrameTail(g_session.load(std::memory_order_acquire));
    // The mod's settings rows in the game's settings screen: the watches, once, and the sections added to a screen that has started.
    ui::mod_settings::OnFrameTail();
    // The player's own skin files made into what a body wears, one step a tick; two flag reads while none is queued.
    coop::skin_file::maker::Tick();
    // The Profile section's skin pictures and list, while that section is on screen; a few flag reads when no screen is up.
    ui::mod_settings::TickProfile();
    // A skin's dress hidden and shown with its body, in session or out of one; one compare per body without a dress.
    coop::skin_effects::Tick();
    // [dev] The mod-settings drill: opens the game's settings screen and drives the
    // presses of its rows and buttons; a latched read when the row is off.
    coop::dev::mod_settings_drill::OnFrameTail(g_session.load(std::memory_order_acquire));
    // [dev] The game's language: the probe's menu line, and the drill that picks a language in the game's own menu; latched
    // reads when their rows are off.
    coop::dev::language_probe::OnFrameTail();
    coop::dev::language_drill::OnFrameTail();
    coop::dev::pause_players_drill::OnFrameTail();
    coop::dev::buildmark_drill::OnFrameTail(g_session.load(std::memory_order_acquire));   // [dev] a latched read when off
    coop::dev::mute_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] a latched read when off
    coop::dev::radio_rule_drill::Tick(g_session.load(std::memory_order_acquire));   // [dev] a latched read when off
    ui::host_tools::window::Tick();   // the Tools window's timed reads; a flag read while it is closed
    coop::dev::world_rules_drill::OnFrameTail();   // [dev] the rules window's drill; a latched read when the row is off
    coop::dev::content_button_drill::OnFrameTail();   // [dev] the Players page's Custom content button; a latched read when off
    coop::dev::host_tools_drill::OnFrameTail();    // [dev] the Tools window's drill; a latched read when the row is off
    coop::dev::keys_drill::OnFrameTail();          // [dev] the rebindable keys' drill; a latched read when the row is off
    // [dev] The turn-on drill: presses Turn on in the browser and the code window and reads the settings file; a latched read
    // when the row is off.
    coop::dev::turn_on_drill::OnFrameTail();
    // [dev] The widget event probe: a page with a slider and a scroll box, driven by posted input; a latched read when the row
    // is off.
    coop::dev::widget_event_probe::OnFrameTail();
    // The one subclass of the game window (close signals, hotkeys, native text fields): found and
    // followed here, in session or out of one, with no present needed.
    coop::input::game_window_proc::Tick();
    TickInputOwner();
    // The saved event keybinds judged against the game's own keys once it can be read (its key table has no signal for
    // that, so it is tried each second, ten times at most); a latched read when nothing is pending.
    ui::event_binds::TickEventBinds();
    TickShutdownHooks();
}

void TickWatchdogs() {
    // The join watchdog runs on the thread that drives the join, never on the present: a player's game has no
    // present hook, so a budget reachable only through it would be dead.
    coop::join_progress::MaybeTimeout();
    coop::death_revive::Watchdog();
}

}  // namespace harness::pump
