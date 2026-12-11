// ui/overlay_texture_probe.cpp -- see ui/overlay_texture_probe.h.

#include "ui/overlay_texture_probe.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "ui/overlay_backend.h"
#include "ue_wrap/core/log.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>

#include "imgui.h"

namespace ui::overlay_texture_probe {
namespace {

namespace backend = ui::overlay_backend;
using Counts = backend::TextureCounts;

enum class Stage : uint8_t { Unread, Idle, Upload, Verdict, Reuse, ReuseVerdict, Drain, Done };
Stage g_stage = Stage::Unread;
bool  g_leak = false;       // the red arm: the release is skipped
void* g_stale = nullptr;    // the handle of the first texture, kept after its release
void* g_second = nullptr;   // the texture uploaded after the first one's slot was free again
bool  g_secondRelease = false;  // the second release of the first handle has been made
Counts g_base{};            // the backend's counts before the first upload (the skin previews may hold some)
Counts g_beforeReuse{};     // the counts the reuse step started from
unsigned g_frames = 0;      // frames spent in the current stage, the bound that makes a run INVALID

constexpr unsigned kSide = 8;
constexpr size_t   kBytes = static_cast<size_t>(kSide) * kSide * 4;
// A bound, never a verdict: DX12 frees a release when its fence passes and Vulkan once ImGui has destroyed
// the image (a few frames), and a swapchain re-arm refuses uploads for a few. Past it the run says INVALID.
constexpr unsigned kMaxFrames = 600;

void ReadArm() {
    const std::string arm = coop::config::ResolveEnum(::coop::config_registry::rows::overlay_texture_probe);
    g_leak = arm == "leak";
    g_stage = (arm == "upload" || g_leak) ? Stage::Upload : Stage::Idle;
    if (g_stage == Stage::Upload)
        UE_LOGI("[TEX-PROBE] armed (%s): the verdict comes from the backend's own texture count", arm.c_str());
}

// A checker of two colours, so a drawn frame is visibly this block and not a blank.
void FillPixels(uint8_t* px) {
    for (unsigned y = 0; y < kSide; ++y)
        for (unsigned x = 0; x < kSide; ++x) {
            uint8_t* p = px + (static_cast<size_t>(y) * kSide + x) * 4;
            const bool on = ((x ^ y) & 1u) != 0;
            p[0] = on ? 0x20 : 0xE0;  // B
            p[1] = on ? 0xA0 : 0x40;  // G
            p[2] = on ? 0xE0 : 0x20;  // R
            p[3] = 0xFF;              // A
        }
}

const char* Rhi() { return backend::Kind() ? backend::Kind() : "?"; }

void Fail(const char* what) {
    UE_LOGE("[TEX-PROBE] FAIL: %s on %s", what, Rhi());
    g_stage = Stage::Done;
}

// Neither FAIL nor PASS: the run could not decide (an environment state, not a defect of the call).
void Invalid(const char* what) {
    UE_LOGW("[TEX-PROBE] INVALID: %s on %s", what, Rhi());
    g_stage = Stage::Done;
}

// The backend's counts; INVALID and false when it refuses to give them (not the render thread).
bool Read(Counts& out) {
    const std::optional<Counts> c = backend::CountTextures();
    if (!c) {
        Invalid("the backend gave no texture count (not the render thread, or no backend selected)");
        return false;
    }
    out = *c;
    return true;
}

bool Same(const Counts& a, const Counts& b) { return a.live == b.live && a.releasing == b.releasing; }

bool HasRef(void* handle) {
    const ImTextureRef r = backend::TextureRef(handle);
    return r._TexData || r._TexID != ImTextureID_Invalid;
}

// The refusals the calls owe, judged on the backend's count and the returned handle, with the
// once-only warnings left unspent: an upload and a release from another thread, a buffer shorter than
// w*h*4, a side over the cap. None may return a handle or move the count.
bool RefusalsHold(const uint8_t* px, void* held) {
    Counts before{};
    if (!Read(before)) return true;  // already INVALID; the caller sees the stage change
    backend::SetQuietRefusals(true);
    void* offThread = reinterpret_cast<void*>(1);
    std::thread t([&] {
        offThread = backend::CreateTextureFromBgra(px, kBytes, kSide, kSide);
        backend::DestroyTexture(held);
    });
    t.join();
    void* shortBuf = backend::CreateTextureFromBgra(px, kBytes - 1, kSide, kSide);
    void* wide = backend::CreateTextureFromBgra(px, kBytes, 4097, 1);
    backend::SetQuietRefusals(false);
    Counts after{};
    if (!Read(after)) return true;
    const bool ok = !offThread && !shortBuf && !wide && Same(after, before);
    if (!ok)
        UE_LOGE("[TEX-PROBE] refusals: off-thread upload=%s short-buffer=%s oversize=%s, count %d/%d -> %d/%d",
                offThread ? "ACCEPTED" : "refused", shortBuf ? "ACCEPTED" : "refused", wide ? "ACCEPTED" : "refused",
                before.live, before.releasing, after.live, after.releasing);
    return ok;
}

// Releases a handle that is not live and reports whether the backend's counts stayed where they were.
bool StaleReleaseIsInert(void* handle) {
    Counts before{}, after{};
    if (!Read(before)) return true;
    backend::SetQuietRefusals(true);
    backend::DestroyTexture(handle);
    backend::SetQuietRefusals(false);
    if (!Read(after)) return true;
    return Same(before, after);
}

void DrawBlock(void* handle) {
    // Foreground list: it needs no window, so the block draws whatever surface is open.
    ImGui::GetForegroundDrawList()->AddImage(backend::TextureRef(handle), ImVec2(16, 16),
                                             ImVec2(16 + 8 * kSide, 16 + 8 * kSide));
}

// Waits for the backend's count to come back to `to`, which is what a release that really reached the
// device does: true when it did. Still live with nothing releasing is a texture nobody will free (FAIL);
// released but not yet freed waits, bounded by frames, which only says INVALID.
bool Drained(const Counts& to, const char* leakWhy) {
    Counts now{};
    if (!Read(now)) return false;
    if (now.live == to.live) return true;
    if (now.releasing == to.releasing) {
        UE_LOGE("[TEX-PROBE] FAIL: %d texture(s) still live and none releasing (%s) on %s", now.live - to.live, leakWhy,
                Rhi());
        g_stage = Stage::Done;
    } else if (++g_frames > kMaxFrames) {
        Invalid("the released texture was not freed from the device in time");
    }
    return false;
}

}  // namespace

bool WantsFrame() {
    if (g_stage == Stage::Unread) ReadArm();
    return g_stage != Stage::Idle && g_stage != Stage::Done;
}

void OnFrame() {
    // Read here too: the arm must not depend on WantsFrame having been asked, which the render gate's
    // short-circuit skips whenever another operand already opened it.
    if (g_stage == Stage::Unread) ReadArm();
    switch (g_stage) {
    case Stage::Upload: {
        uint8_t px[kBytes];
        FillPixels(px);
        if (!Read(g_base)) return;
        void* handle = backend::CreateTextureFromBgra(px, kBytes, kSide, kSide);
        if (!handle) {
            // Retried by frame, not by clock: a swapchain re-arm refuses uploads until it is re-confirmed.
            if (++g_frames > kMaxFrames) Invalid("the upload kept returning null (an overlay that is down or re-arming)");
            return;
        }
        Counts made{};
        if (!Read(made)) return;
        if (made.live != g_base.live + 1 || made.releasing != g_base.releasing)
            return Fail("the backend's live count did not rise by one on the upload");
        if (!RefusalsHold(px, handle)) return Fail("a refusal the calls owe was not made");
        if (!HasRef(handle)) return Fail("TextureRef is empty for the handle");
        DrawBlock(handle);
        // Released in the SAME frame that draws it: the draw list built above is submitted after this
        // call, so a release keyed to anything earlier than that submit (DX12's fence, DX11's refcount)
        // frees the image under its own draw. The leak arm skips this and nothing else.
        if (!g_leak) backend::DestroyTexture(handle);
        g_stale = handle;  // kept: the later steps release it again, as a caller that holds a copy would
        g_frames = 0;
        g_stage = Stage::Verdict;
        return;
    }
    case Stage::Verdict: {
        // The second release of the same handle, a frame after the first (the leak arm never made the
        // first, so a second would be the real one and is skipped). It must change nothing.
        if (!g_leak && !g_secondRelease) {
            g_secondRelease = true;
            if (!StaleReleaseIsInert(g_stale)) return Fail("a second release of one handle changed the backend's count");
        }
        // Reaching this frame means the upload frame went through RenderDrawData. The verdict is the
        // backend's count: back to the baseline once the device object is really gone.
        if (!Drained(g_base, g_leak ? "leak arm: the release was skipped" : "the backend dropped the release")) return;
        UE_LOGI("[TEX-PROBE] uploaded %ux%u on %s, drawn, released", kSide, kSide, Rhi());
        g_stage = Stage::Reuse;
        return;
    }
    case Stage::Reuse: {
        // A new texture takes the freed one's place (the same DX12 slot, quite possibly the same Vulkan or
        // DX11 address); the old handle, released twice already, is released a third time. It must
        // retire nothing, and the new texture must stay live and resolvable.
        uint8_t px[kBytes];
        FillPixels(px);
        if (!Read(g_beforeReuse)) return;
        g_second = backend::CreateTextureFromBgra(px, kBytes, kSide, kSide);
        if (!g_second) return Fail("the upload after the release was refused");
        Counts made{};
        if (!Read(made)) return;
        if (made.live != g_beforeReuse.live + 1) return Fail("the backend's live count did not rise on the second upload");
        if (!StaleReleaseIsInert(g_stale)) return Fail("a stale handle released something once its slot was reused");
        if (HasRef(g_stale)) return Fail("a released handle still resolves to a texture");
        if (!HasRef(g_second)) return Fail("the new texture stopped resolving after a stale release");
        DrawBlock(g_second);
        g_stage = Stage::ReuseVerdict;
        return;
    }
    case Stage::ReuseVerdict: {
        Counts now{};
        if (!Read(now)) return;
        if (now.live != g_beforeReuse.live + 1 || now.releasing != g_beforeReuse.releasing || !HasRef(g_second))
            return Fail("the new texture did not stay live after the stale release");
        backend::DestroyTexture(g_second);
        g_second = nullptr;
        g_frames = 0;
        g_stage = Stage::Drain;
        return;
    }
    case Stage::Drain: {
        if (!Drained(g_base, "the backend dropped the release")) return;
        UE_LOGI("[TEX-PROBE] stale handle released again after its slot was reused: the new texture stayed live "
                "on %s",
                Rhi());
        g_stage = Stage::Done;
        return;
    }
    default:
        return;
    }
}

}  // namespace ui::overlay_texture_probe
