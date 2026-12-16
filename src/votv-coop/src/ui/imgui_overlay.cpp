// ui/imgui_overlay.cpp -- the Dear ImGui host over the game's swap chain. The engine seams that
// deliver each present and each resize live in ui/overlay_seams.cpp and hand every frame to
// OverlayFrame here. The first real present brings ImGui and the RHI backend up
// (ui/overlay_backend.h); each frame runs the ImGui pass and composites the open surfaces. The
// window's messages reach HandleWindowMessage from coop/input/game_window_proc, which owns the one
// subclass of the game window and so works without a present. Capture (the software cursor, the
// input swallow, the SetCursorPos no-op) follows whichever interactive surface is up.
// The diagnostics live in ui/overlay_diag.cpp, the test-only env arming in ui/overlay_test_arm.cpp.

#include "ui/imgui_overlay.h"
#include "ui/native_text_field.h"   // a focused native field claims the key first
#include "ui/native_pointer.h"

#include "ui/overlay_backend.h"
#include "overlay_seams.h"
#include "overlay_backend_internal.h"  // FrameTarget, Rhi

#include "ui/cheat_event_binds.h"
#include "ui/ping_key_pane.h"
#include "ui/overlay_hotkeys.h"
#include "ui/dev_menu.h"
#include "ui/scoreboard.h"
#include "ui/server_browser.h"
#include "ui/boot_warning_dialog.h"
#include "ui/game_build_dialog.h"
#include "ui/config_review_panel.h"
#include "coop/content_policy/offer_prompt.h"
#include "coop/input/game_window_proc.h"
#include "coop/session/rig_ready.h"
#include "coop/session/session_ended.h"
#include "ui/content_offer_dialog.h"
#include "ui/end_reason_dialog.h"
#include "ui/host_save_picker.h"
#include "ui/loading_screen.h"
#include "ui/console.h"
#include "ui/hud.h"
#include "ui/net_stats_panel.h"
#include "ui/chat_input.h"
#include "ui/atlas_watch.h"
#include "ui/overlay_diag.h"
#include "ui/overlay_test_arm.h"
#include "ui/overlay_texture_probe.h"
#include "ui/overlay_cursor.h"
#include "ui/fonts.h"
#include "ui/scale.h"
#include "ui/style.h"
#include "ui/voice_panel.h"
#include "coop/comms/chat_sync.h"
#include "ui/multiplayer_menu.h"
#include "coop/voice/voice_chat.h"
#include "ui/join_curtain.h"  // instant-world: the short curtain (full-viewport alpha-fade cover)
#include "coop/session/join_progress.h"
#include "coop/dev/frame_gaps.h"
#include "coop/dev/perf_probe.h"
#include "coop/dev/input_focus_probe.h"
#include "coop/dev/worldless_frames.h"
#include "coop/input/input_owner.h"
#include "ue_wrap/core/hook.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#include "imgui.h"
#include "backends/imgui_impl_win32.h"

// ImGui's Win32 backend message handler (defined in imgui_impl_win32.cpp).
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg,
                                                             WPARAM wParam, LPARAM lParam);

namespace ui::imgui_overlay {
namespace {

// user32!SetCursorPos, hooked to no-op UE4's per-tick cursor recentre while a surface captures, so
// the cursor can track the mouse over the menu.
using SetCursorPosFn = BOOL(WINAPI*)(int, int);
SetCursorPosFn  g_setCursorPosTrampoline  = nullptr;
void*           g_setCursorPosTarget = nullptr;

HWND    g_hwnd    = nullptr;

// The last built frame published an input claim (a capturing surface, or typed text). The claim is published
// and the cursor transition runs only inside a built frame, so the frame after the surface closes must still
// be built to publish the release; this keeps the render gate open for exactly that one. Render thread only.
bool    g_lastFrameHeldInput = false;

std::atomic<bool> g_installed{false};   // hooks installed
std::atomic<bool> g_imguiReady{false};  // first-present init done (backend live)
std::atomic<bool> g_visible{false};        // F1 dev menu shown
std::atomic<bool> g_scoreboard{false};     // player-list scoreboard shown (real tilde key)
std::atomic<bool> g_scoreboardForced{false};  // VOTVCOOP_SCOREBOARD_OPEN test override (survives focus reset)

// ---- surface state ----
// The F1 dev menu is always interactive; the tilde player list is interactive for the host (the
// action board) and a passive peek for clients. Capture = the cursor, the input swallow and the
// recentre no-op, on whenever an interactive surface is up.
inline bool MenuOpen()    { return g_visible.load(std::memory_order_relaxed); }
inline bool ScoreOpen()   { return g_scoreboard.load(std::memory_order_relaxed) ||
                                   g_scoreboardForced.load(std::memory_order_relaxed); }
inline bool BrowserOpen() { return ui::server_browser::IsOpen(); }
inline bool PickerOpen()  { return ui::host_save_picker::IsOpen(); }
inline bool LoadingOpen() { return ui::loading_screen::IsOpen(); }
inline bool ConsoleOpen() { return ui::console::IsOpen(); }
inline bool ChatOpen()    { return ui::chat_input::IsOpen(); }
inline bool VoiceOpen()   { return ui::voice_panel::IsOpen(); }
inline bool EndReasonOpen() { return ui::end_reason_dialog::IsOpen(); }
inline bool BootWarningOpen()   { return ui::boot_warning_dialog::IsOpen(); }
inline bool GameBuildOpen()     { return ui::game_build_dialog::IsOpen(); }
inline bool ConfigReviewOpen()  { return ui::config_review_panel::IsOpen(); }
inline bool ContentOfferOpen()  { return coop::content_policy::offer_prompt::IsOpen(); }
// VOTV's native pause menu is up (a render-thread-safe atomic in multiplayer_menu); the passive HUD
// and the chat never draw over it.
inline bool PauseMenuOpen() { return coop::multiplayer_menu::IsPauseMenuOpen(); }
inline bool AnyOpen()     { return MenuOpen() || ScoreOpen() || BrowserOpen() || PickerOpen() ||
                                   LoadingOpen() || ConsoleOpen() || ChatOpen() || VoiceOpen() ||
                                   EndReasonOpen() || BootWarningOpen() || GameBuildOpen() || ConfigReviewOpen() ||
                                   ContentOfferOpen(); }
inline bool CaptureActive() {
    // No surface captures while ImGui is down: none of them can draw, and a capture without a
    // drawn surface would only suppress the cursor recentre and the game's input.
    if (!g_imguiReady.load(std::memory_order_acquire)) return false;
    // The surfaces that take the cursor and input; the host scoreboard is one, the client
    // scoreboard is a passive peek.
    return MenuOpen() || BrowserOpen() || PickerOpen() || LoadingOpen() || ConsoleOpen() ||
           ChatOpen() || VoiceOpen() || EndReasonOpen() || BootWarningOpen() || GameBuildOpen() ||
           ConfigReviewOpen() || ContentOfferOpen() || (ScoreOpen() && ui::scoreboard::LocalIsHost());
}

// While an interactive surface owns input, swallow UE4's per-tick cursor recentre so the one OS
// cursor tracks the mouse.
BOOL WINAPI SetCursorPosDetour(int x, int y) {
    ui::overlay_diag::NoteSetCursorPos(x, y);
    // Before the swallow: a suppressed write still proves the game is mouselooking, which is what
    // decides whether a capture transition has pointer ownership to hand back
    // (ui/overlay_cursor.h).
    ui::overlay_cursor::NoteGameCursorWrite();
    if (CaptureActive()) return TRUE;
    return g_setCursorPosTrampoline(x, y);
}

// The gate state the key trace reports, handed over only once the probe is armed: three predicate
// evaluations per key message would otherwise feed a line nobody prints.
inline void ProbeKeyMsg(UINT msg, WPARAM wParam, const char* verdict) {
    if (!coop::dev::input_focus_probe::IsArmed()) return;
    ui::overlay_diag::NoteKeyMsg(msg, wParam, verdict,
                                 {CaptureActive(), ChatOpen(), PauseMenuOpen()});
}

// First-present bring-up; true once ImGui and the RHI backend are live. On any failure it releases
// what it acquired this call.
bool BringUp(const overlay_backend::FrameTarget& t) {
    // The DX seams read the window off the swapchain descriptor; no window, no overlay yet.
    if (!t.hwnd) return false;

    if (!overlay_backend::CaptureDevice(t)) return false;

    bool ctxCreated = false;
    if (!ImGui::GetCurrentContext()) { ImGui::CreateContext(); ctxCreated = true; }
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;     // don't litter a layout .ini next to the game
    io.MouseDrawCursor = true;    // ImGui draws its own cursor; the WM_SETCURSOR hide and the
                                  // SetCursorPos no-op keep it the only one, and tracking
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;  // arrow-key move + Enter/Space activate
    // Resolution scale: seeded from the client size before the first bake, so fonts and style are
    // born at this resolution's size (ui/scale.h).
    ui::scale::LoadUserPrefOnce();  // ini ui.scale (the F1 "UI size" pref)
    RECT rc{};
    if (::GetClientRect(t.hwnd, &rc))
        ui::scale::NoteViewport(static_cast<float>(rc.right - rc.left),
                                static_cast<float>(rc.bottom - rc.top));
    ui::scale::ConsumeRebuild();  // the initial bake right here applies it
    // Reset, then scale (ui::style::MaybeRescale's shape): ScaleAllSizes is cumulative, and a
    // SEH-swallowed half bring-up can re-enter with an already scaled style.
    ui::style::Rebuild();
    if (!ImGui_ImplWin32_Init(t.hwnd)) {
        UE_LOGE("imgui_overlay: ImGui_ImplWin32_Init failed");
        if (ctxCreated) { ImGui::DestroyContext(); ui::fonts::OnContextDestroyed();
                          ui::atlas_watch::OnContextDestroyed(); }
        overlay_backend::AbandonCapture();
        return false;
    }
    if (!overlay_backend::InitRenderer(t)) {
        ImGui_ImplWin32_Shutdown();
        if (ctxCreated) { ImGui::DestroyContext(); ui::fonts::OnContextDestroyed();
                          ui::atlas_watch::OnContextDestroyed(); }
        overlay_backend::AbandonCapture();
        return false;
    }

    // Fonts after the renderer, as an invariant: ImFontAtlasBuildMain samples RendererHasTextures,
    // set inside InitRenderer, at the instant it runs, and a build before it would lock in an eager
    // atlas under the dynamic regime. Load() builds nothing today; the order makes the hazard
    // impossible rather than merely absent.
    ui::fonts::Load();

    g_hwnd = t.hwnd;
    UE_LOGI("imgui_overlay: %s bring-up OK (hwnd=%p) -- F1 toggles the menu",
            overlay_backend::Kind(), g_hwnd);
    return true;
}


// The SEH-guarded per-frame ImGui pass (render thread): a fault hides the surfaces rather than
// taking down the render thread.
void RenderFrameGuarded(const overlay_backend::FrameTarget& t) {
    __try {
        ui::style::MaybeRescale(g_hwnd);
        ui::voice_panel::CommitAbandonedDrag();
        overlay_backend::NewFrame();
        ImGui_ImplWin32_NewFrame();  // sets io.MousePos from the real OS cursor (WM_MOUSEMOVE / GetCursorPos)
        // The software cursor only for interactive surfaces; the passive client scoreboard shows
        // none.
        ImGui::GetIO().MouseDrawCursor = CaptureActive();
        ImGui::NewFrame();

        // The atlas is lazy (it grows, repacks and discards bakes while the game runs), and this is
        // the one site that watches it. Inside the frame, since an out-of-frame atlas query poisons
        // TexIsBuilt, and at the start, so it measures what the previous frame did.
        ui::atlas_watch::OnFrame();
        ui::overlay_texture_probe::OnFrame();  // dev probe of CreateTextureFromBgra; silent unless armed

        // The always-on passive HUD (nameplates, the chat and event feed), drawn first so the
        // surfaces sit on top; it never captures input. Suppressed under the native pause menu,
        // which our pass would otherwise draw over.
        if (ui::hud::IsActive() && !PauseMenuOpen()) ui::hud::Render();
        // The network-stats overlay (F1 > Network > Stats, off by default): passive, suppressed
        // under the pause menu, independent of hud::IsActive() (a solo host sees it too).
        if (ui::net_stats_panel::Enabled() && !PauseMenuOpen()) ui::net_stats_panel::Render();

        if (MenuOpen())    ui::dev_menu::Render();
        if (ScoreOpen())   ui::scoreboard::Render();
        if (VoiceOpen())   ui::voice_panel::Render();
        if (BrowserOpen()) ui::server_browser::Render();
        // The end-reason modal draws after the browser, which a failed join reopens, so it layers
        // on top; after a close following the join it draws over the menu the flee landed on.
        if (ui::end_reason_dialog::IsOpen()) ui::end_reason_dialog::Render();
        // The config review (the settings check): persistent until dismissed, under the
        // boot-warning modal and over the regular surfaces.
        if (ConfigReviewOpen()) ui::config_review_panel::Render();
        // The custom-content window of a joined client: over the regular surfaces, under the install-problem modals.
        if (ContentOfferOpen()) ui::content_offer_dialog::Render();
        // The game-build popup (the game is not the build this Multivoid was made for), under the
        // boot-warning modal and only while that one is closed: one updated game can arm both, and the
        // install problem is read first.
        if (GameBuildOpen() && !BootWarningOpen()) ui::game_build_dialog::Render();
        // The boot-warning modal (an install problem found at boot) layers over whatever is up
        // until acknowledged.
        if (ui::boot_warning_dialog::IsOpen()) ui::boot_warning_dialog::Render();
        if (PickerOpen())  ui::host_save_picker::Render();
        if (ChatOpen() && !PauseMenuOpen()) ui::chat_input::Render();
        // The console, then the loading screen, draw last, so the connecting UI sits on top during
        // a join.
        if (ConsoleOpen()) ui::console::Render();
        // The join curtain: a full-viewport cover on the background draw list, drawn
        // unconditionally (it no-ops when inactive) because its fade runs after the loading panel
        // closes at SnapshotComplete.
        coop::join_curtain::Render();
        if (LoadingOpen()) ui::loading_screen::Render();

        // Publish "the overlay is capturing typed text" for the hotkey pollers (voice PTT, freecam,
        // the spawn menu), whose GetAsyncKeyState reads must not fire on a keystroke meant for a
        // field. WantTextInput, or the chat-open latch for the one focus-handoff frame.
        const bool overlayText = ImGui::GetIO().WantTextInput || ui::chat_input::IsOpen();
        coop::input::input_owner::PublishOverlayOwnsText(overlayText);

        // The cursor ownership transition (MTA's CLocalGUI::Draw shape), before the probe so it
        // observes the state the frame draws with.
        const bool capture = CaptureActive();
        ui::overlay_cursor::FrameTransition(g_hwnd, capture, g_setCursorPosTrampoline);
        ui::overlay_diag::CursorFrame(g_hwnd, capture, g_setCursorPosTrampoline);
        g_lastFrameHeldInput = capture || overlayText;
        ImGui::Render();
        overlay_backend::RenderDrawData(t);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        UE_LOGE("imgui_overlay: SEH in render frame -- hiding surfaces to protect the render thread");
        g_lastFrameHeldInput = false;  // the handler below publishes the release itself
        g_visible.store(false, std::memory_order_relaxed);
        ui::cheat_panes::CancelEventBindCapture();
        g_scoreboard.store(false, std::memory_order_relaxed);
        ui::voice_panel::Close();  // re-fault guard, same as the picker/loading below
        ui::server_browser::Close();
        // The end-reason modal's pending notice is its open flag: clear it, or a faulted Render
        // re-enters every frame.
        coop::join_progress::ClearNotice();
        // The boot-warning modal's pending text is its open flag, the same guard.
        ui::boot_warning_dialog::Clear();
        ui::game_build_dialog::Clear();  // the same guard
        coop::content_policy::offer_prompt::Clear();
        // The picker too: left open, a faulted Render re-enters every frame.
        ui::host_save_picker::Close();
        // The loading screen (which also resets join_progress, so a faulted join does not stay
        // connecting) and the console.
        ui::loading_screen::Close();
        ui::console::Close();
        // Unlatch the text-capture publish: a fault above skips the per-frame publish, and with the
        // chat open at the fault every gated hotkey would stay dead. Close the field and publish
        // keys-live, the frame's normal end state.
        ui::chat_input::Close();
        coop::input::input_owner::PublishOverlayOwnsText(false);
    }
}

// SEH-guarded first-present bring-up (also on the render thread).
bool BringUpGuarded(const overlay_backend::FrameTarget& t) {
    __try { return BringUp(t); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        UE_LOGE("imgui_overlay: SEH during ImGui bring-up -- overlay disabled this run");
        return false;
    }
}

// One frame of overlay work; the swapchain arrives from whichever present seam fired. Handed to the backend
// as a hook (ui/overlay_backend.h), so it is private to this file.
void OverlayFrame(const overlay_backend::FrameTarget& t) {
    // The perf probe's frame count (the anchor for ms/frame): a relaxed increment when armed, a
    // bool load when off. It is also the instrument that shows a present seam unlinked (fps=0 while
    // everything else ticks), so it stays on this path.
    coop::dev::perf_probe::NoteFrame();
    // The frame clock a drill arms: the gap to the previous present (one bool load when no drill runs it).
    coop::dev::frame_gaps::NoteFrame();
    // Time the whole detour body up to, not including, the engine's own present, into the
    // OverlayPresent bucket; a perf_probe::Scope would fire after the present returns and swallow
    // the vsync wait.
    const bool perfOn = coop::dev::perf_probe::Armed();
    const unsigned long long perfT0 = perfOn ? coop::dev::perf_probe::NowTicks() : 0;
    // The input probe samples even with no surface open (the state in which the game owns text), so
    // it hangs off the present, not the ImGui pass.
    coop::dev::input_focus_probe::NoteFrame();
    // Count frames presented per WorldKind: the one place "does the game present frames when no
    // world exists" can be asked.
    coop::dev::worldless_frames::NoteFrame();
    // The bring-up below is the DX targets'; a Vulkan target is brought up by its own engine seam
    // (BringUpFromSeam).
    const bool dxTarget = t.rhi == overlay_backend::Rhi::Dx11 || t.rhi == overlay_backend::Rhi::Dx12;
    if (dxTarget && !g_imguiReady.load(std::memory_order_acquire)) {
        if (BringUpGuarded(t)) g_imguiReady.store(true, std::memory_order_release);
        // Not brought up yet: present normally.
    }

    // Render when a surface is open, the passive HUD has something to show, or the join curtain is
    // fading (it must keep drawing for its 0.4 s fade after the loading panel drops). The curtain
    // is in the render gate only, not AnyOpen, which also gates input and the cursor. A frame that
    // published an input claim is followed by one more, which publishes its release and runs the cursor's
    // exit edge: without it a peer with no HUD and no curtain, once its last surface closed, would keep
    // the claim published (typed-text capture, the cursor's capture state) until the next surface opened.
    // The probe's want is asked on its own, before the chain, so that it reads its arm on the first
    // ready present whatever the other operands say (a short-circuited operand is never evaluated).
    const bool imguiReady = g_imguiReady.load(std::memory_order_acquire);
    const bool probeWantsFrame = imguiReady && ui::overlay_texture_probe::WantsFrame();
    if (imguiReady &&
        (AnyOpen() || ui::hud::IsActive() || coop::join_curtain::IsActive() || g_lastFrameHeldInput ||
         probeWantsFrame)) {
        overlay_backend::EnsureTarget(t);  // recreate the render target after a resize
        RenderFrameGuarded(t);
    }
    if (perfOn) {
        coop::dev::perf_probe::AddTicks(coop::dev::perf_probe::Bucket::OverlayPresent,
                                        coop::dev::perf_probe::NowTicks() - perfT0);
    }
}

}  // namespace

bool ImguiReady() { return g_imguiReady.load(std::memory_order_acquire); }

namespace {

// The bring-up for a target whose own engine seam owns it (Vulkan), as a backend hook.
bool BringUpFromSeam(const overlay_backend::FrameTarget& t) {
    if (g_imguiReady.load(std::memory_order_acquire)) return true;
    if (!BringUpGuarded(t)) return false;
    g_imguiReady.store(true, std::memory_order_release);
    return true;
}

// A backend that went down after the bring-up (Vulkan's, on a failed call of its own) stops the overlay for
// the run: no hotkey opens a surface and CaptureActive() is false, so no input is swallowed for a UI that no
// longer draws.
void OverlayDown() { g_imguiReady.store(false, std::memory_order_release); }

// The gate that keeps T from opening the chat bar, in the order the hotkey asks them; null when none does.
// The window procedure opens the bar on exactly this answer, so a name it gives is the gate in the way.
const char* ChatOpenGate(bool ignoreForeground) {
    if (!g_imguiReady.load(std::memory_order_acquire)) return "ImGui is not up";
    if (CaptureActive()) return "a surface holds input";
    if (PauseMenuOpen()) return "the pause menu is open";
    if (!ignoreForeground && !coop::input::input_owner::IsForeground())
        return "this process's window is not the foreground window";
    if (!coop::input::input_owner::KeyFreeOfTextOwner(ui::overlay_hotkeys::kChatVk)) return "the game or a menu owns text input";
    if (!coop::chat_sync::SessionActive()) return "no coop session is active";
    return nullptr;
}
}  // namespace

std::string ChatOpenBlocker(bool ignoreForeground) {
    const char* gate = ChatOpenGate(ignoreForeground);
    if (!gate) return std::string();
    std::string out = gate;
    if (CaptureActive()) out += " (" + CaptureOwners() + ")";
    return out;
}

bool HandleWindowMessage(void* hwndRaw, unsigned msg, uintptr_t wParam, intptr_t lParam,
                         intptr_t& result) {
    HWND hwnd = static_cast<HWND>(hwndRaw);
    ui::overlay_diag::NoteWndProcMsg(msg);
    ui::overlay_diag::NoteWndProcThread();
    ui::native_pointer::OnWindowMessage(msg, wParam, lParam);   // a drill's posted pointer, while it holds it
    // A surface that cannot draw must not open: ImGui draws every surface, so the hotkeys below act
    // only once it is up, and CaptureActive() is false until then, which leaves the engine's cursor
    // recentre and the game's keys alone under an RHI the overlay does not present through. The
    // native text fields are not gated: they need no ImGui.
    const bool imguiUp = g_imguiReady.load(std::memory_order_acquire);
    // Losing focus drops the scoreboard: a background window never receives the tilde WM_KEYUP, so
    // a hold-to-peek would stick open. Falls through to the game.
    if (msg == WM_KILLFOCUS) {
        g_scoreboard.store(false, std::memory_order_relaxed);
        ui::cheat_panes::CancelEventBindCapture();
        ui::ping_key_pane::CancelCapture();
    }
    if (!MenuOpen()) {
        ui::cheat_panes::CancelEventBindCapture();
        ui::ping_key_pane::CancelCapture();
    }
    if (imguiUp && MenuOpen() &&
        (ui::cheat_panes::HandleEventBindCapture(msg, wParam, lParam) ||
         ui::ping_key_pane::HandleCapture(msg, wParam, lParam))) {
        result = 0;
        return true;
    }
    // F1 toggles the menu; the key is consumed. State, not the ShowCursor counter, drives the
    // cursor: VOTV shows the OS cursor during play, and the SetCursorPos no-op lets it track.
    if (msg == WM_KEYDOWN && wParam == ui::overlay_hotkeys::kMenuVk && imguiUp &&
        (MenuOpen() || coop::input::input_owner::MayTakeKey(ui::overlay_hotkeys::kMenuVk))) {
        const bool next = !g_visible.load(std::memory_order_relaxed);
        g_visible.store(next, std::memory_order_relaxed);
        if (!next) {
            ui::cheat_panes::CancelEventBindCapture();
            ui::ping_key_pane::CancelCapture();
        }
        result = 0;
        return true;
    }
    // Tilde (VK_OEM_3, the physical key above TAB on every layout) opens the player list: the host
    // toggles the interactive board, a client holds to peek. Swallowed from the game and from
    // ImGui. Not TAB, which is the game's inventory key. On a fresh install this key also opens
    // UE4's developer console (DefaultInput.ini ConsoleKeys=Tilde), which the swallow takes away.
    if (msg == WM_KEYDOWN && wParam == ui::overlay_hotkeys::kPlayerListVk && imguiUp &&
        (ScoreOpen() || coop::input::input_owner::MayTakeKey(ui::overlay_hotkeys::kPlayerListVk))) {
        if (ui::scoreboard::LocalIsHost()) {
            if ((lParam & (1 << 30)) == 0)  // ignore auto-repeat while held
                g_scoreboard.store(!g_scoreboard.load(std::memory_order_relaxed), std::memory_order_relaxed);
        } else {
            g_scoreboard.store(true, std::memory_order_relaxed);
        }
        result = 0;
        return true;
    }
    if (msg == WM_KEYUP && wParam == ui::overlay_hotkeys::kPlayerListVk && imguiUp &&
        (ScoreOpen() || coop::input::input_owner::MayTakeKey(ui::overlay_hotkeys::kPlayerListVk))) {
        if (!ui::scoreboard::LocalIsHost()) g_scoreboard.store(false, std::memory_order_relaxed);
        result = 0;
        return true;
    }
    // A press of a user-bound event key is taken when no overlay surface captures input and the game
    // does not own text input; its auto-repeats are taken too and fire nothing. Only the press is
    // recorded here; the event fires from a task posted to the game thread (ui/cheat_event_binds.h).
    // The cheap question first: with no bound key live, nothing below is asked.
    if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) && imguiUp && ui::cheat_panes::EventBindsLive() &&
        !CaptureActive() && !PauseMenuOpen() &&
        coop::input::input_owner::MayTakeKey(static_cast<unsigned>(wParam)) &&
        ui::cheat_panes::TryTriggerEventBind(static_cast<uint16_t>(wParam), (lParam & (1 << 30)) != 0)) {
        result = 0;
        return true;
    }
    // T opens the chat input, only mid-session and only when no surface owns input (typing 't' into
    // the browser's name field must not pop the chat); the press is swallowed so the bar does not
    // start with a "t". Known gap: !CaptureActive() means the loading screen and the host
    // scoreboard, which own input but no text, still swallow T, so chat is unreachable during a
    // join; curing it means splitting CaptureActive by whether the surface takes typed text.
    if (msg == WM_KEYDOWN && wParam == ui::overlay_hotkeys::kChatVk && imguiUp && ChatOpenGate(false) == nullptr) {
        ProbeKeyMsg(msg, wParam, "SWALLOWED by the T-chat hotkey");
        ui::chat_input::Open();
        result = 0;
        return true;
    }
    // V toggles the voice settings panel: opens only while voice runs and no surface owns typed
    // input, closes whenever the panel is up; both edges are swallowed. Surfaces with text fields
    // never coexist with the panel, so the close path cannot eat a typed letter.
    if (msg == WM_KEYDOWN && wParam == ui::overlay_hotkeys::kVoicePanelVk && imguiUp && (lParam & (1 << 30)) == 0) {
        if (VoiceOpen()) { ui::voice_panel::Close(); result = 0; return true; }
        if (!CaptureActive() && coop::input::input_owner::MayTakeKey(ui::overlay_hotkeys::kVoicePanelVk) &&
            coop::voice_chat::Enabled()) {
            ui::voice_panel::Toggle();
            result = 0;
            return true;
        }
    }
    // ESC with the chat open closes it and falls through, so the pause menu opens as it normally
    // would; after Close() the capture block below no longer swallows this keydown.
    if (msg == WM_KEYDOWN && wParam == VK_ESCAPE && imguiUp && ChatOpen()) {
        ui::chat_input::Close();
    }
    // The block below calls ImGui, so it too waits for the bring-up.
    if (imguiUp) {
        // ImGui must see the release of every key it saw pressed: a surface can close on a key's
        // WM_KEYDOWN (chat's Enter-submit, the ESC-close above), and an up routed to the game would
        // latch that key down in ImGui, so every later InputText insta-submits. Releases and
        // WM_CHAR are fed unconditionally; feeding alone never captures, since the swallow below
        // stays gated.
        const bool release = (msg == WM_KEYUP || msg == WM_SYSKEYUP || msg == WM_CHAR);
        if (CaptureActive() || release)
            ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam);

        if (CaptureActive()) {
            // Force-hide the OS cursor over the client area (ImGui draws its own): SetCursor(NULL)
            // wins regardless of UE4's ShowCursor count, and TRUE halts further WM_SETCURSOR
            // processing.
            if (msg == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT) {
                ::SetCursor(nullptr);
                result = TRUE;
                return true;
            }
            // Swallow the input the game would act on, WM_INPUT included: it is UE4's raw-input
            // mouselook feed, and the camera would spin under the menu.
            switch (msg) {
                case WM_INPUT:
                case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP:
                case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_MBUTTONDOWN: case WM_MBUTTONUP:
                case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
                case WM_KEYDOWN: case WM_KEYUP: case WM_CHAR:
                case WM_SYSKEYDOWN: case WM_SYSKEYUP:
                    ProbeKeyMsg(msg, wParam, "SWALLOWED by CaptureActive");
                    result = 1;
                    return true;
                default: break;
            }
        }
    }
    // A focused native text field takes the key here, the only place it can: the native screens are
    // hand-wired widget trees that Slate never routes keystrokes into (a UEditableTextBox with
    // keyboard focus read its Text back empty after two WM_CHARs, measured). Below the
    // CaptureActive block on purpose, in the gap it leaves: a native screen up and no ImGui
    // surface. Escape is only half handled here; the screens poll the physical key and ask
    // ConsumeEscape() at their edge.
    if (msg == WM_CHAR && ui::native_text_field::OnChar(static_cast<wchar_t>(wParam))) {
        ProbeKeyMsg(msg, wParam, "SWALLOWED by a native text field");
        result = 1;
        return true;
    }
    if ((msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) &&
        ui::native_text_field::OnKeyDown(static_cast<int>(wParam))) {
        ProbeKeyMsg(msg, wParam, "SWALLOWED by a native text field");
        result = 1;
        return true;
    }

    if (msg == WM_KEYDOWN || msg == WM_KEYUP || msg == WM_CHAR ||
        msg == WM_SYSKEYDOWN || msg == WM_SYSKEYUP)
        ProbeKeyMsg(msg, wParam, "passed to the GAME");
    return false;
}

bool Init() {
    // First, before any early return: the native text fields and the hotkeys work without ImGui, so a failed
    // Init keeps them. Init runs before the first subclass of the window (harness::Start).
    coop::input::game_window_proc::SetMessageFilter(&HandleWindowMessage);
    // The two panels that hold a session's text close when the session ends (coop::session_ended).
    coop::session_ended::surfaces.Add(&ui::chat_input::Close);
    coop::session_ended::surfaces.Add(&ui::voice_panel::Close);
    // The overlay judges its draw seams at the first milestone that means a world is up (coop::rig_ready).
    coop::rig_ready::milestones.Add(&OnMilestone);
    if (g_installed.load(std::memory_order_acquire)) return true;
    if (!ue_wrap::hook::Init()) { UE_LOGE("imgui_overlay: hook::Init failed"); return false; }
    // The backend and the seams under it reach this host only through these four hooks, set before any seam is armed.
    ui::overlay_backend::SetOverlayHooks({&ImguiReady, &OverlayFrame, &BringUpFromSeam, &OverlayDown});
    int seamsArmed = 0, seamsTotal = 0;
    if (!ui::overlay_seams::Install(seamsArmed, seamsTotal)) return false;
    // Hook user32!SetCursorPos to neutralise UE4's cursor recentre while a surface captures;
    // non-fatal, the cursor just tracks less cleanly.
    if (HMODULE u32 = ::GetModuleHandleW(L"user32.dll")) {
        g_setCursorPosTarget = reinterpret_cast<void*>(::GetProcAddress(u32, "SetCursorPos"));
        if (g_setCursorPosTarget &&
            ue_wrap::hook::Install(g_setCursorPosTarget, &SetCursorPosDetour,
                                   reinterpret_cast<void**>(&g_setCursorPosTrampoline))) {
            UE_LOGI("imgui_overlay: SetCursorPos hook installed (@%p) -- UE4 cursor recenter is "
                    "neutralized while the menu is up so the OS cursor tracks the mouse", g_setCursorPosTarget);
        } else {
            UE_LOGW("imgui_overlay: could not hook SetCursorPos -- cursor may not track over the menu");
            g_setCursorPosTarget = nullptr;
        }
    }
    // The swapchain-creation timing probe (log only: whether our boot precedes the game's swapchain
    // creation).
    ui::overlay_backend::InstallCreationProbe();
    g_installed.store(true, std::memory_order_release);
    // Test-only env arming (the test launcher's entry into the UI surfaces),
    // ui/overlay_test_arm.cpp; inert unless a VOTVCOOP_* test variable is set.
    ui::overlay_test_arm::ArmFromEnv();
    UE_LOGI("imgui_overlay: draw seam installed on the ENGINE present path (%d of %d "
            "engine seams armed) -- ImGui brings up on the first frame; press F1 "
            "in-game for the menu", seamsArmed, seamsTotal);
    return true;
}

void OnMilestone(const char* milestone) {
    if (milestone && (std::strcmp(milestone, "hosting") == 0 || std::strcmp(milestone, "world-ready") == 0 ||
                      std::strcmp(milestone, "solo-world") == 0))
        ui::overlay_seams::NoteWorldUp();
}

void SetVisible(bool visible) {
    g_visible.store(visible, std::memory_order_relaxed);
    if (!visible) ui::cheat_panes::CancelEventBindCapture();
}
// Forced, not g_scoreboard, so it survives the host losing focus to the launching client window
// (WM_KILLFOCUS clears only the real key).
void ForceScoreboardOpen() { g_scoreboardForced.store(true, std::memory_order_relaxed); }

std::string CaptureOwners() {
    // By value: a pointer into a function-local static would alias between two %s in one log line.
    // Mirrors CaptureActive() term for term; a term added there and not here stops this naming the
    // surface holding the mouse.
    std::string buf;
    auto add = [&buf](const char* n) {
        if (!buf.empty()) buf += '+';
        buf += n;
    };
    if (MenuOpen())          add("devMenu(F1)");
    if (BrowserOpen())       add("imguiBrowser");
    if (PickerOpen())        add("savePicker");
    if (LoadingOpen())       add("loading");
    if (ConsoleOpen())       add("console");
    if (ChatOpen())          add("chat");
    if (VoiceOpen())         add("voice");
    if (EndReasonOpen())     add("endReason");
    if (BootWarningOpen())   add("bootWarning");
    if (GameBuildOpen())     add("gameBuild");
    if (ConfigReviewOpen())  add("configReview");
    if (ContentOfferOpen())  add("contentOffer");
    if (ScoreOpen() && ui::scoreboard::LocalIsHost()) add("scoreboard");
    return buf.empty() ? std::string("none") : buf;
}

// ---- process exit ----
// No teardown here: a dying process needs only to stop new detour entries, and hook::Shutdown's
// blanket disable does that for every patch; hook::Uninstall would corrupt the trampoline in place.

}  // namespace ui::imgui_overlay
