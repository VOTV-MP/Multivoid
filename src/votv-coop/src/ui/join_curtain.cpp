// ui/join_curtain.cpp -- see ui/join_curtain.h. The instant-world SHORT curtain.

#include "ui/join_curtain.h"

#include "coop/session/join_curtain_state.h"

#include "imgui.h"

#include <atomic>
#include <cstdint>

namespace coop::join_curtain {
namespace {

namespace S = coop::join_curtain_state;

// The fade is the render thread's: the join's request word (join_curtain_state) says Hidden, Shown or
// DismissRequested; the fade's clock is ImGui's, and the game thread has no ImGui context before the first
// presented frame, so Render, inside a frame, owns the transition that reads it. It takes a recorded
// DismissRequested by stamping g_fadeStart and publishing g_fading, and it ends the fade through
// join_curtain_state::FadeDone. A Show or Reset between Render's read and its exchange wins, as the request word
// is the only state they touch; Render sees it on its next read and drops g_fading. A Show or Reset followed by
// a BeginDismiss between two frames leaves DismissRequested again with g_fading still set, so the fade also
// carries the join_curtain_state generation it began under: a fade of an earlier generation is not running.
std::atomic<double>   g_fadeStart{0.0};  // ImGui::GetTime() when Render took the dismissal
std::atomic<unsigned> g_fadeGen{0};      // join_curtain_state::Generation() when Render took the dismissal
std::atomic<bool>     g_fading{false};   // Render took the dismissal: the fade is running (DismissRequested stays set)

// A fade is running when Render took it under the cover's current generation.
bool FadeRunning(unsigned generation) {
    return g_fading.load(std::memory_order_acquire) && g_fadeGen.load(std::memory_order_relaxed) == generation;
}

std::atomic<uint64_t> g_passes{0};     // Render calls finished: the frames the cover has had its say in

constexpr float kFadeSeconds = 0.40f;  // smooth 1->0 dismiss (not a hard snap); the world fades in assembled

}  // namespace

bool IsActive() {
    return S::Get() != S::Request::Hidden;
}

bool AwaitingFade() {
    const S::Request r = S::Get();
    return r == S::Request::Shown || (r == S::Request::DismissRequested && !FadeRunning(S::Generation()));
}

uint64_t RenderPasses() {
    return g_passes.load(std::memory_order_acquire);
}

namespace {

void DrawCover() {
    S::Request r = S::Get();
    const unsigned generation = S::Generation();  // after the request: a new request carries its new count
    const bool running = FadeRunning(generation);
    if (r != S::Request::DismissRequested) g_fading.store(false, std::memory_order_relaxed);  // none, or raised again
    if (r == S::Request::Hidden) return;

    if (r == S::Request::DismissRequested && !running) {
        // Inside a frame, so the context exists. The start and its generation are stored before the fade is
        // published; a fade of an earlier generation is withdrawn first so no reader pairs it with the new count.
        g_fading.store(false, std::memory_order_relaxed);
        g_fadeStart.store(ImGui::GetTime(), std::memory_order_relaxed);
        g_fadeGen.store(generation, std::memory_order_relaxed);
        g_fading.store(true, std::memory_order_release);
        r = S::Get();  // still DismissRequested, or what a Show/Reset made of it in between
        if (r != S::Request::DismissRequested) g_fading.store(false, std::memory_order_relaxed);
        if (r == S::Request::Hidden) return;
    }

    float alpha = 1.0f;
    if (r == S::Request::DismissRequested) {
        const double start = g_fadeStart.load(std::memory_order_relaxed);
        const float t = static_cast<float>(ImGui::GetTime() - start) / kFadeSeconds;
        if (t >= 1.0f) {
            // Fade complete: nothing to draw, and the cover is no longer active, so the overlay stops being
            // asked for a frame on its account. A Show/Reset since the read wins the exchange. The request
            // leaves DismissRequested before the fade is dropped, so AwaitingFade is never true in between.
            S::FadeDone();
            g_fading.store(false, std::memory_order_relaxed);
            return;
        }
        alpha = 1.0f - (t < 0.0f ? 0.0f : t);
    }

    // Full-viewport black cover on the BACKGROUND draw list: ON TOP of the game world, BEHIND the loading
    // panel (an ImGui window). At alpha=1 the world is fully hidden; during the fade the already-assembled
    // world bleeds through smoothly.
    const ImGuiIO& io = ImGui::GetIO();
    const ImU32 col = IM_COL32(0, 0, 0, static_cast<int>(alpha * 255.0f + 0.5f));
    ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), io.DisplaySize, col);
}

}  // namespace

void Render() {
    DrawCover();
    g_passes.fetch_add(1, std::memory_order_release);  // after the pass: a reader of the count sees its effect
}

}  // namespace coop::join_curtain
