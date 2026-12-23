// ui/imgui_overlay.cpp -- the Dear ImGui host over the game's swap chain. ui/overlay_seams.cpp
// listens on the engine's present (ue_wrap/engine/present_seam), brackets its resize and hands
// every frame to OverlayFrame here. The first real present brings ImGui and the RHI backend up
// (ui/overlay_backend.h). No window is drawn and no input is taken: an ImGui frame is built only for
// what asks for one, the texture probe and the font selftest (ui/atlas_watch).
// The diagnostics live in ui/overlay_diag.cpp.

#include "ui/imgui_overlay.h"
#include "ui/overlay_backend.h"
#include "overlay_seams.h"
#include "overlay_backend_internal.h"  // FrameTarget, Rhi

#include "coop/session/rig_ready.h"
#include "ui/atlas_watch.h"
#include "ui/overlay_diag.h"
#include "ui/overlay_texture_probe.h"
#include "ui/overlay_cursor.h"
#include "ui/fonts.h"
#include "ui/scale.h"
#include "ui/style.h"
#include "coop/dev/perf_probe.h"
#include "coop/input/game_window_proc.h"
#include "ue_wrap/core/hook.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <atomic>
#include <cstring>

#include "imgui.h"
#include "backends/imgui_impl_win32.h"

namespace ui::imgui_overlay {
namespace {

// user32!SetCursorPos, detoured to watch the game's recentre writes (ui/overlay_diag, ui/overlay_cursor); every write
// goes through.
using SetCursorPosFn = BOOL(WINAPI*)(int, int);
SetCursorPosFn  g_setCursorPosTrampoline  = nullptr;
void*           g_setCursorPosTarget = nullptr;

HWND    g_hwnd    = nullptr;

// A pass faulted: the font check no longer asks for frames, or a fault before its verdict would repeat on every present.
bool    g_passFaulted = false;

std::atomic<bool> g_installed{false};   // hooks installed
std::atomic<bool> g_imguiReady{false};  // first-present init done (backend live)

BOOL WINAPI SetCursorPosDetour(int x, int y) {
    ui::overlay_diag::NoteSetCursorPos(x, y);
    ui::overlay_cursor::NoteGameCursorWrite();
    return g_setCursorPosTrampoline(x, y);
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
    // Resolution scale: seeded from the client size before the first bake, so fonts and style are
    // born at this resolution's size (ui/scale.h).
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
    UE_LOGI("imgui_overlay: %s bring-up OK (hwnd=%p)", overlay_backend::Kind(), g_hwnd);
    return true;
}


// The SEH-guarded per-frame ImGui pass (render thread): a fault is caught rather than taking down the render
// thread.
void RenderFrameGuarded(const overlay_backend::FrameTarget& t) {
    __try {
        ui::style::MaybeRescale(g_hwnd);
        overlay_backend::NewFrame();
        ImGui_ImplWin32_NewFrame();  // sets io.MousePos from the real OS cursor (WM_MOUSEMOVE / GetCursorPos)
        ImGui::NewFrame();

        // The atlas is lazy (it grows, repacks and discards bakes while the game runs), and this is
        // the one site that watches it. Inside the frame, since an out-of-frame atlas query poisons
        // TexIsBuilt, and at the start, so it measures what the previous frame did.
        ui::atlas_watch::OnFrame();
        ui::overlay_texture_probe::OnFrame();  // dev probe of CreateTextureFromBgra; silent unless armed

        ImGui::Render();
        overlay_backend::RenderDrawData(t);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        UE_LOGE("imgui_overlay: SEH in render frame -- caught, to protect the render thread");
        g_passFaulted = true;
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
    // Time the overlay's frame, without the engine's own present, into the OverlayPresent bucket.
    const bool perfOn = coop::dev::perf_probe::Armed();
    const unsigned long long perfT0 = perfOn ? coop::dev::perf_probe::NowTicks() : 0;
    // The bring-up below is the DX targets'; a Vulkan target is brought up by its own engine seam
    // (BringUpFromSeam).
    const bool dxTarget = t.rhi == overlay_backend::Rhi::Dx11 || t.rhi == overlay_backend::Rhi::Dx12;
    if (dxTarget && !g_imguiReady.load(std::memory_order_acquire)) {
        if (BringUpGuarded(t)) g_imguiReady.store(true, std::memory_order_release);
        // Not brought up yet: present normally.
    }

    // A frame is built only for what asks: the texture probe while armed, and the font selftest. The probe is asked
    // first, so that it reads its arm on the first ready present.
    const bool imguiReady = g_imguiReady.load(std::memory_order_acquire);
    if (imguiReady && (ui::overlay_texture_probe::WantsFrame() ||
                       (!g_passFaulted && ui::atlas_watch::WantsFrame()))) {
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
// the run.
void OverlayDown() { g_imguiReady.store(false, std::memory_order_release); }

}  // namespace

bool Init() {
    // The overlay judges its draw seams at the first world milestone (coop::rig_ready) that can judge them.
    coop::rig_ready::milestones.Add(&OnMilestone);
    if (g_installed.load(std::memory_order_acquire)) return true;
    if (!ue_wrap::hook::Init()) { UE_LOGE("imgui_overlay: hook::Init failed"); return false; }
    // The backend and the seams under it reach this host only through these four hooks, set before any seam is armed.
    ui::overlay_backend::SetOverlayHooks({&ImguiReady, &OverlayFrame, &BringUpFromSeam, &OverlayDown});
    int seamsArmed = 0, seamsTotal = 0;
    if (!ui::overlay_seams::Install(seamsArmed, seamsTotal)) return false;
    // Detour user32!SetCursorPos for the diagnostics' watch of the game's writes; non-fatal.
    if (HMODULE u32 = ::GetModuleHandleW(L"user32.dll")) {
        g_setCursorPosTarget = reinterpret_cast<void*>(::GetProcAddress(u32, "SetCursorPos"));
        if (g_setCursorPosTarget &&
            ue_wrap::hook::Install(g_setCursorPosTarget, &SetCursorPosDetour,
                                   reinterpret_cast<void**>(&g_setCursorPosTrampoline))) {
            UE_LOGI("imgui_overlay: SetCursorPos hook installed (@%p)", g_setCursorPosTarget);
        } else {
            UE_LOGW("imgui_overlay: could not hook SetCursorPos");
            g_setCursorPosTarget = nullptr;
        }
    }
    // The swapchain-creation timing probe (log only: whether our boot precedes the game's swapchain
    // creation).
    ui::overlay_backend::InstallCreationProbe();
    g_installed.store(true, std::memory_order_release);
    UE_LOGI("imgui_overlay: draw seam installed on the ENGINE present path (%d of %d "
            "engine seams armed) -- ImGui brings up on the first frame", seamsArmed, seamsTotal);
    return true;
}

void OnMilestone(const char* milestone) {
    if (milestone && (std::strcmp(milestone, "hosting") == 0 || std::strcmp(milestone, "world-ready") == 0 ||
                      std::strcmp(milestone, "solo-world") == 0)) {
        const HWND game = static_cast<HWND>(coop::input::game_window_proc::Hwnd());
        ui::overlay_seams::NoteWorldUp(::IsIconic(game) != FALSE);  // false for a window not yet found
    }
}

// ---- process exit ----
// No teardown here: a dying process needs only to stop new detour entries, and hook::Shutdown's
// blanket disable does that for every patch; hook::Uninstall would corrupt the trampoline in place.

}  // namespace ui::imgui_overlay
