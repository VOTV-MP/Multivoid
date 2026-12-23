// ui/join_cover.cpp -- see ui/join_cover.h. The look is the frame's (ui/native_window_frame) over a black scrim.

#include "ui/join_cover.h"

#include "coop/dev/join_cover_drill.h"
#include "coop/dev/join_resend_drill.h"
#include "coop/session/join_curtain_state.h"
#include "coop/session/join_progress.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ui/native_window_frame.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"
#include "ue_wrap/engine/widget_click.h"
#include "ue_wrap/engine/widget_values.h"
#include "ue_wrap/engine/world_identity.h"

#include <chrono>
#include <cstdint>
#include <string>

namespace ui::join_cover {
namespace {

namespace CS = coop::join_curtain_state;
namespace jp = coop::join_progress;
namespace E  = ue_wrap::engine;
namespace FR = ui::native_window_frame;
namespace NS = ui::native_screen;
namespace P  = ue_wrap::profile;
namespace SF = ui::native_surface;
namespace U  = ue_wrap::umg;
namespace WC = ue_wrap::widget_click;
namespace WI = ue_wrap::world_identity;

constexpr float kLinePx = 26.f;     // the step's line
constexpr float kBarPx = 14.f;      // the progress bar
constexpr float kSmallPx = 22.f;    // the numbers and the hint under it, each kept while empty
constexpr float kSidePx = 24.f;     // the lines' room left and right
constexpr uint64_t kSecondsFromMs = 3000;    // a step without numbers counts its seconds from here
constexpr uint64_t kHintFromMs = 30000;      // ... and says what may be slow from here
constexpr float kFadeSeconds = 0.40f;
constexpr auto kLeavingLimit = std::chrono::seconds(60);   // the way out is given up past this
constexpr uint32_t kBytesPerStepShown = 104858;   // a tenth of a MB, the download line's grain

constexpr uint8_t kCollapsed = 1, kHidden = 2, kHitTestInvisible = 3, kSelfHitTestInvisible = 4;

struct Parts {
    void* root = nullptr;
    void* window = nullptr;
    void* title = nullptr;
    void* status = nullptr;
    void* bar = nullptr;
    void* amount = nullptr;
    void* hint = nullptr;
    void* row = nullptr;
    void* cancel = nullptr;
};

// What the panel says.
struct Screen {
    std::string title, status, amount, hint;
    float fraction = -1.f;   // the bar; below 0 there is none
    bool button = false;
    Step step = Step::None;
};

// What the text is made of: the screen is composed again only when one of these moves.
struct Seen {
    int phase = -1, stage = -1, request = -1;
    uint32_t applied = 0, total = 0, downloaded = 0, totalBytes = 0;
    uint64_t seconds = 0;
    bool cancelled = false;
    bool operator==(const Seen& o) const {
        return phase == o.phase && stage == o.stage && request == o.request && applied == o.applied && total == o.total &&
               downloaded == o.downloaded && totalBytes == o.totalBytes && seconds == o.seconds && cancelled == o.cancelled;
    }
};

SF::Handle g_surface;
Parts g_parts;
Screen g_shown;              // what the widgets were last given
Seen g_seen;
std::string g_host;          // the join's label, kept over the way out
bool g_wasActive = false;
bool g_cancelled = false;    // this join's Cancel was pressed here
bool g_fading = false;
unsigned g_fadeGen = 0;
std::chrono::steady_clock::time_point g_fadeStart;
std::chrono::steady_clock::time_point g_leavingSince;   // when the way out was first seen; zero off it
uint32_t g_failedGen = 0;    // the world generation in which the cover could not be shown
uint32_t g_cancelPresses = 0;

std::wstring W(const std::string& s) { return coop::text::FromUtf8Lossy(s.c_str()); }

Seen Look() {
    Seen s;
    s.request = static_cast<int>(CS::Get());
    s.cancelled = g_cancelled;
    if (!jp::Active()) return s;
    const jp::View v = jp::Snapshot();
    g_host = v.host;
    s.phase = static_cast<int>(v.phase);
    s.stage = static_cast<int>(v.stage);
    s.applied = v.applied;
    s.total = v.total;
    s.downloaded = v.doneBytes / kBytesPerStepShown;
    s.totalBytes = v.totalBytes;
    s.seconds = v.stageMs / 1000;
    return s;
}

std::string Formatted(const char* fmt, const char* arg) {
    char buf[320];
    l10n::Fmt(buf, sizeof(buf), fmt, arg);
    return buf;
}

Screen Compose() {
    Screen s;
    const bool active = jp::Active();
    if (active) {
        const jp::View v = jp::Snapshot();
        g_host = v.host;
        s.button = !g_cancelled;
        switch (v.phase) {
        case jp::Phase::Connecting:
            s.step = v.stage == jp::Stage::WaitingForWorld ? Step::Saving : Step::Connecting;
            s.status = s.step == Step::Saving ? l10n::T("Waiting for the host to save its world...") : l10n::T("Connecting...");
            break;
        case jp::Phase::Downloading:
            s.step = Step::Downloading;
            s.status = l10n::T("Downloading the world...");
            break;
        case jp::Phase::LoadingWorld:
            s.step = Step::Loading;
            s.status = l10n::T("Loading the world...");
            break;
        default:
            s.step = Step::Receiving;
            s.status = l10n::T("Receiving the host's changes...");
            break;
        }
        if (g_cancelled) {
            s.status = v.phase == jp::Phase::LoadingWorld ? l10n::T("Cancelled. Leaving when the world has loaded.")
                                                          : l10n::T("Cancelled.");
        } else if (v.phase == jp::Phase::Downloading && v.totalBytes > 0) {
            char buf[160];
            l10n::Fmt(buf, sizeof(buf), l10n::T("%1$.1f of %2$.1f MB"), static_cast<double>(v.doneBytes) / (1024.0 * 1024.0),
                      static_cast<double>(v.totalBytes) / (1024.0 * 1024.0));
            s.amount = buf;
            s.fraction = static_cast<float>(v.doneBytes) / static_cast<float>(v.totalBytes);
        } else if (v.phase == jp::Phase::Receiving && v.total > 0) {
            char buf[160];
            l10n::Fmt(buf, sizeof(buf), l10n::T("%1$u of %2$u objects"), v.applied, v.total);
            s.amount = buf;
            s.fraction = static_cast<float>(v.applied) / static_cast<float>(v.total);
        } else {
            if (v.stageMs >= kSecondsFromMs) {
                char buf[64];
                l10n::Fmt(buf, sizeof(buf), l10n::T("%d s"), static_cast<int>(v.stageMs / 1000));
                s.amount = buf;
            }
            if (v.stageMs >= kHintFromMs) s.hint = l10n::T("The host may have a large world. You can cancel at any time.");
        }
    } else if (CS::Get() == CS::Request::Leaving) {
        s.step = Step::Leaving;
        s.status = g_cancelled ? l10n::T("Cancelled. Leaving the world...") : l10n::T("Leaving the world...");
    } else {
        // No join of ours behind the cover: the host is sending its world again to a player already in the game.
        // Cancel shows the world and keeps the player in the session.
        s.step = Step::Receiving;
        s.status = l10n::T("Receiving the host's changes...");
        s.button = true;
    }
    s.title = g_host.empty() ? std::string(l10n::T("Joining a game")) : Formatted(l10n::T("Joining %s"), g_host.c_str());
    return s;
}

// Writes into the tree what differs from `before` (all of it for a tree just built).
void Write(const Screen& s, const Screen* before) {
    auto text = [&](void* widget, const std::string Screen::*field) {
        if (widget && (!before || before->*field != s.*field)) E::SetWidgetText(widget, W(s.*field).c_str());
    };
    text(g_parts.title, &Screen::title);
    text(g_parts.status, &Screen::status);
    text(g_parts.amount, &Screen::amount);
    text(g_parts.hint, &Screen::hint);
    if (!before || before->fraction != s.fraction) {
        E::SetWidgetVisibility(g_parts.bar, s.fraction >= 0.f ? kHitTestInvisible : kHidden);
        if (s.fraction >= 0.f) U::SetProgressPercent(g_parts.bar, s.fraction > 1.f ? 1.f : s.fraction);
    }
    if (!before || before->button != s.button)
        E::SetWidgetVisibility(g_parts.row, s.button ? kSelfHitTestInvisible : kHidden);
}

void Refresh() {
    if (!SF::CoverStands()) return;   // between two worlds there is no tree to write into
    const Seen seen = Look();
    if (seen == g_seen) return;
    g_seen = seen;
    Screen next = Compose();
    if (next.step != g_shown.step) UE_LOGI("join_cover: line 1 is now %s", StepName(next.step));
    Write(next, &g_shown);
    g_shown = std::move(next);
}

void Cancel() {
    if (g_cancelled) return;
    if (!jp::Active()) {
        if (CS::Get() != CS::Request::Shown) return;   // on the way out, or lifting already
        ++g_cancelPresses;
        if (coop::dev::join_resend_drill::CancelIgnored()) return;   // [dev] the red arm
        UE_LOGI("join_cover: cancel pressed with no join behind the cover -- it lifts");
        CS::BeginDismiss();
        return;
    }
    g_cancelled = true;
    ++g_cancelPresses;
    UE_LOGI("join_cover: cancel pressed");
    jp::RequestCancel();
    Refresh();
}

void OnClicked(void*, void*) { Cancel(); }

void OnKey(SF::Key key) {
    if (key == SF::Key::Back) Cancel();   // Enter does nothing
}

void Unbind() {
    if (g_parts.cancel) WC::Unbind(g_parts.cancel);
}

void OnOtherWorld() noexcept { CS::EndLeaving(); }

// A line of its own height, kept while it is empty.
void* Line(void* column, float height, int32_t px, const ue_wrap::FLinearColor& color) {
    void* const box = NS::Spawn(L"SizeBox", column);
    void* const text = box ? NS::Spawn(P::name::TextBlockClass, box) : nullptr;
    if (!text) return nullptr;
    U::SetSizeBoxHeight(box, height);
    U::StyleTextBlock(text, px, color, NS::kJustCenter);
    FR::Face(text);
    U::SetContent(box, text);
    void* const slot = NS::AddVFill(column, box, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, kSidePx, 0.f, kSidePx, 0.f);
    return text;
}

void* Bar(void* column) {
    void* const box = NS::Spawn(L"SizeBox", column);
    void* const bar = box ? NS::Spawn(L"ProgressBar", box) : nullptr;
    if (!bar) return nullptr;
    U::SetSizeBoxHeight(box, kBarPx);
    U::SetContent(box, bar);
    U::SetProgressFillColor(bar, NS::Accent());
    void* const slot = NS::AddVFill(column, box, 0.f, NS::kFill, NS::kTop);
    NS::SetSlotPadding(slot, P::off::UVerticalBoxSlot_Padding, kSidePx, 0.f, kSidePx, 0.f);
    return bar;
}

// The tree, holding what the join says at this moment.
void* Build() {
    Unbind();
    g_parts = Parts{};
    g_fading = false;
    Screen now = Compose();
    FR::Spec spec;
    spec.title = now.title;
    spec.tag = "join cover";
    spec.scrimAlpha = 1.f;   // nothing behind the cover shows
    FR::Frame frame;
    if (!FR::Build(spec, frame)) return nullptr;
    g_parts.root = frame.root;
    g_parts.window = frame.window;
    g_parts.title = frame.title;
    g_parts.row = frame.buttonRow;
    // The title wraps between words; a word wider than the window (a host's name) is cut at the window's edge by the band.
    if (frame.titleBand) U::SetClipping(frame.titleBand, 1);
    g_parts.status = Line(frame.column, kLinePx, FR::kBodyPx + 2, NS::Text());
    g_parts.bar = Bar(frame.column);
    g_parts.amount = Line(frame.column, kSmallPx, FR::kBodyPx, NS::Text());
    g_parts.hint = Line(frame.column, kSmallPx + FR::kEndPx, FR::kBodyPx, NS::Dim());
    g_parts.cancel = FR::AddButton(frame, l10n::Tc("hud", "Cancel"), 0.f);
    if (!g_parts.status || !g_parts.bar || !g_parts.amount || !g_parts.hint || !g_parts.cancel ||
        !WC::BindClicked(g_parts.cancel, &OnClicked)) {
        UE_LOGE("join_cover: the panel did not build (status=%p bar=%p amount=%p hint=%p cancel=%p)", g_parts.status,
                g_parts.bar, g_parts.amount, g_parts.hint, g_parts.cancel);
        return nullptr;
    }
    Write(now, nullptr);
    g_seen = Look();
    g_shown = std::move(now);
    return frame.root;
}

// The new world's tree, built inside the world edge.
void* Rebuild() {
    if (!coop::dev::join_cover_drill::SkipsRebuild()) return Build();
    Unbind();   // [dev] the red arm: no tree in the new world, and none of the last world's widgets kept
    g_parts = Parts{};
    return nullptr;
}

void Forget() {
    g_surface = {};
    g_parts = Parts{};
    g_shown = Screen{};
    g_seen = Seen{};
    g_fading = false;
    g_cancelled = false;
    g_host.clear();
}

void Drop(const char* why) {
    Unbind();
    SF::Hide(g_surface);
    Forget();
    UE_LOGI("join_cover: down (%s)", why);
}

void OnReleased() {
    Unbind();
    Forget();
    g_failedGen = WI::Generation();
    UE_LOGW("join_cover: the cover did not stand in this world -- this join is not covered in it");
}

void Raise() {
    if (!WI::CurrentWorld() || g_failedGen == WI::Generation()) return;   // mid-travel: there is no world to show in
    static const bool s_listening = WI::AddOtherListener(&OnOtherWorld);
    (void)s_listening;
    void* const root = Build();
    SF::Callbacks callbacks;
    callbacks.onKey = &OnKey;
    callbacks.onReleased = &OnReleased;
    callbacks.onWorld = &Rebuild;
    if (root) g_surface = SF::Show(root, SF::kZCover, SF::Input::Cover, callbacks);
    if (!g_surface.valid()) {
        Unbind();
        Forget();
        g_failedGen = WI::Generation();
        UE_LOGE("join_cover: the cover could not be shown -- this join is not covered in this world");
        return;
    }
    UE_LOGI("join_cover: up, line 1 is %s", StepName(g_shown.step));
}

// The panel goes at once and the black fades to the world. With no tree to fade the cover just goes.
void Fade() {
    const unsigned gen = CS::Generation();
    if (!g_fading || g_fadeGen != gen) {
        g_fading = true;
        g_fadeGen = gen;
        g_fadeStart = std::chrono::steady_clock::now();
        if (SF::CoverStands()) E::SetWidgetVisibility(g_parts.window, kCollapsed);
        UE_LOGI("join_cover: lifting");
    }
    const float t = std::chrono::duration<float>(std::chrono::steady_clock::now() - g_fadeStart).count() / kFadeSeconds;
    if (t < 1.f && SF::CoverStands()) {
        E::SetWidgetRenderOpacity(g_parts.root, 1.f - t);
        return;
    }
    CS::FadeDone();
    g_fading = false;
    if (CS::Get() == CS::Request::Hidden) Drop("lifted");
}

// A join that asks again during a fade has its panel back.
void Unfade() {
    g_fading = false;
    if (!SF::CoverStands()) return;
    E::SetWidgetRenderOpacity(g_parts.root, 1.f);
    E::SetWidgetVisibility(g_parts.window, kSelfHitTestInvisible);
}

}  // namespace

const char* StepName(Step step) {
    switch (step) {
    case Step::None:        return "none";
    case Step::Connecting:  return "connecting";
    case Step::Saving:      return "saving";
    case Step::Downloading: return "downloading";
    case Step::Loading:     return "loading";
    case Step::Receiving:   return "receiving";
    case Step::Leaving:     return "leaving";
    }
    return "?";
}

void Tick() {
    UE_ASSERT_GAME_THREAD("join_cover::Tick");
    const bool active = jp::Active();
    const CS::Request request = CS::Get();
    // A clock, because a travel that never arrives announces nothing: a way out this long is given up.
    if (request != CS::Request::Leaving) {
        g_leavingSince = {};
    } else if (const auto now = std::chrono::steady_clock::now(); g_leavingSince == std::chrono::steady_clock::time_point{}) {
        g_leavingSince = now;
    } else if (now - g_leavingSince >= kLeavingLimit) {
        UE_LOGW("join_cover: the way out has not reached the menu in 60 s -- the cover is given up");
        CS::EndLeaving();
    }
    if (!active && request == CS::Request::Hidden) {
        if (g_surface.valid()) Drop("nothing asks for it");
        g_wasActive = false;
        return;
    }
    if (active && !g_wasActive) g_cancelled = false;   // a new join
    g_wasActive = active;
    if (!g_surface.valid()) Raise();
    if (!g_surface.valid()) return;
    SF::CoverTick();
    if (!active && request == CS::Request::DismissRequested) {
        Fade();
        return;
    }
    if (g_fading) Unfade();
    Refresh();
}

bool Up() { return g_surface.valid(); }

uint32_t CancelPresses() { return g_cancelPresses; }

bool ReadInViewport(bool& inViewport) {
    return g_surface.valid() && SF::CoverStands() && U::IsInViewport(g_parts.root, inViewport);
}

Step CurrentStep() { return g_shown.step; }

void* CancelButton() {
    return g_surface.valid() && SF::CoverStands() && g_shown.button ? g_parts.cancel : nullptr;
}

}  // namespace ui::join_cover
