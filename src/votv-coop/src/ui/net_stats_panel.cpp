// ui/net_stats_panel.cpp -- see ui/net_stats_panel.h.

#include "ui/net_stats_panel.h"

#include "l10n/l10n.h"

#include "coop/config/config.h"
#include "coop/content_policy/transfer_hud.h"
#include "coop/net/net_stats.h"
#include "coop/net/session.h"
#include "coop/text/utf8_codec.h"
#include "ui/native_screen.h"
#include "ui/native_surface.h"
#include "ui/pause_menu_state.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/sdk_profile.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_widget.h"
#include "ue_wrap/engine/umg_build.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>

namespace ui::net_stats_panel {
namespace {

namespace CF = coop::config;
namespace NT = coop::net::net_stats;
namespace TH = coop::content_policy::transfer_hud;
namespace E  = ue_wrap::engine;
namespace U  = ue_wrap::umg;
namespace P  = ue_wrap::profile;
namespace NS = ui::native_screen;
namespace SF = ui::native_surface;

std::atomic<bool> g_enabled{false};
std::once_flag g_prefOnce;

void LoadPrefOnce() {
    std::call_once(g_prefOnce, [] {
        g_enabled.store(CF::ResolveFlag(::coop::config_registry::rows::ui_netstats), std::memory_order_relaxed);
    });
}

// The row's subscriber. The lazy load runs first so a call_once still resolving on another
// thread cannot store an older read after this one.
void OnNetStatsRowChanged() {
    LoadPrefOnce();
    g_enabled.store(CF::ResolveFlag(::coop::config_registry::rows::ui_netstats), std::memory_order_relaxed);
}

// ---- formatting (auto units) --------------------------------------------------

// "999 B/s" -> "123.4 KB/s" -> "12.34 MB/s". Wire rates never reach GB/s here.
void FmtRate(double bps, char* out, size_t n) {
    if (bps < 1000.0)            std::snprintf(out, n, "%.0f B/s", bps);
    else if (bps < 1000.0 * 1024) std::snprintf(out, n, "%.1f KB/s", bps / 1024.0);
    else                          std::snprintf(out, n, "%.2f MB/s", bps / (1024.0 * 1024.0));
}

// "999 B" -> "123.4 KB" -> "123.4 MB" -> "1.23 GB".
void FmtBytes(uint64_t b, char* out, size_t n) {
    const double d = static_cast<double>(b);
    if (b < 1000)                          std::snprintf(out, n, "%llu B", static_cast<unsigned long long>(b));
    else if (d < 1000.0 * 1024)            std::snprintf(out, n, "%.1f KB", d / 1024.0);
    else if (d < 1000.0 * 1024 * 1024)     std::snprintf(out, n, "%.1f MB", d / (1024.0 * 1024.0));
    else                                   std::snprintf(out, n, "%.2f GB", d / (1024.0 * 1024.0 * 1024.0));
}

// ---- the lines ----------------------------------------------------------------

// Top to bottom. The box is anchored by its bottom, so a line added above these does not move them.
enum Line { kTransfer, kPing, kDown, kUp, kLines };

// The traffic line `fmt` names: the rate and the total padded to fixed widths, which the monospaced font turns into
// columns.
std::wstring TrafficText(const char* fmt, double bps, uint64_t total) {
    char rate[32], tot[32], rateCol[40], totCol[40], line[256];
    FmtRate(bps, rate, sizeof(rate));
    FmtBytes(total, tot, sizeof(tot));
    std::snprintf(rateCol, sizeof(rateCol), "%10s", rate);
    std::snprintf(totCol, sizeof(totCol), "%8s", tot);
    l10n::Fmt(line, sizeof(line), fmt, rateCol, totCol);
    return coop::text::FromUtf8Lossy(line);
}

// The stats' first line, from what was measured: a part with no number is left out, and with neither the line is empty.
std::wstring LinkText(const NT::Snapshot& s, bool host) {
    char line[256] = {};
    if (s.pingMaxMs >= 0 && s.lossPct >= 0)
        l10n::Fmt(line, sizeof(line),
                  host ? l10n::T("highest ping %1$d ms  loss %2$d%%") : l10n::T("ping %1$d ms  loss %2$d%%"),
                  s.pingMaxMs, s.lossPct);
    else if (s.pingMaxMs >= 0)
        l10n::Fmt(line, sizeof(line), host ? l10n::T("highest ping %d ms") : l10n::T("ping %d ms"), s.pingMaxMs);
    else if (s.lossPct >= 0)
        l10n::Fmt(line, sizeof(line), l10n::T("loss %d%%"), s.lossPct);
    return coop::text::FromUtf8Lossy(line);
}

std::wstring TransferText() {
    char line[256];
    return TH::Line(line, sizeof(line)) > 0 ? coop::text::FromUtf8Lossy(line) : std::wstring();
}

// Whether a download's line is owed: one atomic read while none runs.
bool TransferRuns() {
    // [dev] The red arm of coop/dev/picture_drill_line: the download is left out of the panel. Read once.
    static const bool red = CF::ResolveFlag(::coop::config_registry::rows::picture_drill_line_off);
    return !red && TH::Active();
}

// ---- the widget ---------------------------------------------------------------

// One above the nameplates (ui/nameplate_widget's kViewportZ, 200), so a plate held at this corner never covers a number;
// under every screen and dialog of ours (1000 and up).
constexpr int kViewportZ = 201;
// The game's FPS counter's own look (ui_UI's txt_fps): the stat font at 25 with a black shadow of 1.5.
constexpr int32_t kFontSize = 25;
constexpr float kShadowUnits = 1.5f;
constexpr float kMarginUnits = 10.f;   // from the lower right corner, Slate units
constexpr uint8_t kCollapsed = 1, kHitTestInvisible = 3;   // ESlateVisibility

SF::Handle g_surface;
void* g_block[kLines] = {};     // the text blocks of the tree on the viewport; alive while its surface is held
std::wstring g_text[kLines];    // what each block was last written; empty = collapsed
int g_ping = -1;                // the ping the stats' first line holds, -1 none
uint32_t g_seq = 0;             // the last look: the publish it read, the switch, the download and the pause menu
bool g_sawOn = false;
bool g_sawTransfer = false;
uint32_t g_transferRev = 0;     // the download numbers the first line was last written from
bool g_sawPause = false;
bool g_released = false;        // the surface was taken from us, so the next tick looks whatever it last saw
bool g_buildFailed = false;     // said once, and not tried again until the switch is turned off or a download ends

// [dev] The red arm of coop/dev/netstats_drill: lines that stand with a ping take no later numbers. Read once.
bool RedHoldsText() {
    static const bool red = CF::ResolveEnum(::coop::config_registry::rows::netstats_drill) == "red";
    return red && g_surface.valid() && g_ping >= 0;
}

void ForgetTree() {
    g_surface = {};
    g_ping = -1;
    for (int i = 0; i < kLines; ++i) {
        g_block[i] = nullptr;
        g_text[i].clear();
    }
}

// native_surface released the surface (a level travel, the menu going): it is already hidden and unpinned.
void OnReleased() {
    ForgetTree();
    g_released = true;
}

// A box in the lower right corner holding one right-justified text block per line, every block collapsed until it is
// written. Null when a part does not build or attach.
void* BuildTree(void* outer) {
    NS::CornerBox corner;
    if (!NS::BuildCornerBox(outer, NS::Corner::LowerRight, kMarginUnits, kMarginUnits, corner)) return nullptr;
    for (void*& block : g_block) {
        block = NS::Spawn(P::name::TextBlockClass, corner.box);
        if (!block || !U::StyleTextBlock(block, kFontSize, NS::Text(), NS::kJustRight, U::FontFace::Terminal) ||
            !U::SetTextShadow(block, kShadowUnits, kShadowUnits, NS::Black()) ||
            !NS::AddVFill(corner.box, block, 0.f, NS::kFill, NS::kTop))
            return nullptr;
        E::SetWidgetVisibility(block, kCollapsed);
    }
    return corner.root;
}

// The tree built and on the viewport. False with no viewport yet (the next look asks again) and on a failed build.
bool Show() {
    if (g_buildFailed || !SF::ViewportReady()) return false;
    void* const outer = E::GetWorldContext();   // the GameInstance
    if (!outer) return false;
    void* const root = BuildTree(outer);
    if (root) g_surface = SF::Show(root, kViewportZ, SF::Input::None, {nullptr, &OnReleased});
    if (!g_surface.valid()) {
        ForgetTree();
        g_buildFailed = true;
        UE_LOGW("net_stats_panel: the lines did not build or did not reach the viewport; turning the switch off and on, "
                "or the next download, tries again");
        return false;
    }
    // native_surface puts a root on the viewport as Visible, which would take the clicks under it; these lines take none.
    E::SetWidgetVisibility(root, kHitTestInvisible);
    return true;
}

void TakeDown() {
    if (!g_surface.valid()) return;
    SF::Hide(g_surface);
    ForgetTree();
}

// A block is written only when its text changed; an empty line takes no room.
void WriteLine(int i, const std::wstring& want) {
    if (want == g_text[i]) return;
    if (want.empty() != g_text[i].empty())
        E::SetWidgetVisibility(g_block[i], want.empty() ? kCollapsed : kHitTestInvisible);
    E::SetWidgetText(g_block[i], want.c_str());
    g_text[i] = want;
}

// The download's line, empty while none runs. The count is read first, so numbers that move meanwhile are written next tick.
void WriteTransfer() {
    g_transferRev = TH::Revision();
    WriteLine(kTransfer, TransferRuns() ? TransferText() : std::wstring());
}

}  // namespace

void SubscribeRow() {
    CF::Subscribe(::coop::config_registry::rows::ui_netstats, &OnNetStatsRowChanged);
}

bool Enabled() {
    LoadPrefOnce();
    return g_enabled.load(std::memory_order_relaxed);
}

void Tick(const coop::net::Session* session) {
    NT::Snapshot s;
    NT::Get(s);
    const bool on = Enabled();
    const bool transfer = TransferRuns();
    const bool paused = ui::pause_menu_state::IsPauseMenuOpen();
    const bool published = s.publishSeq != g_seq && !RedHoldsText();
    const bool moved = g_released || published || on != g_sawOn || transfer != g_sawTransfer || paused != g_sawPause;
    if (!moved) {
        if (!transfer) return;
        if (g_surface.valid()) {   // only the download's numbers can have moved
            if (TH::Revision() != g_transferRev) WriteTransfer();
            return;
        }
    }
    if ((!on && g_sawOn) || (!transfer && g_sawTransfer)) g_buildFailed = false;
    g_released = false;
    g_seq = s.publishSeq;
    g_sawOn = on;
    g_sawTransfer = transfer;
    g_sawPause = paused;

    if ((!on && !transfer) || paused || !session || !s.connected || s.peers <= 0) {
        TakeDown();
        return;
    }
    if (!g_surface.valid() && !Show()) return;
    // The words are looked up at each write, so a language change shows with the next numbers.
    std::wstring want[kLines];
    if (on) {
        want[kPing] = LinkText(s, session->role() == coop::net::Role::Host);
        want[kDown] = TrafficText(l10n::T("down %1$s  %2$s"), s.inBps, s.bytesRecv);
        want[kUp] = TrafficText(l10n::T("up %1$s  %2$s"), s.outBps, s.bytesSent);
    }
    for (int i = kPing; i < kLines; ++i) WriteLine(i, want[i]);
    WriteTransfer();
    g_ping = on ? s.pingMaxMs : -1;
}

View Look() {
    static_assert(kLines == 4, "View carries one pointer per line");
    return View{SF::IsShown(g_surface), g_surface.valid(), g_sawOn, g_ping,
                {g_block[kPing], g_block[kDown], g_block[kUp]}, g_block[kTransfer]};
}

}  // namespace ui::net_stats_panel
