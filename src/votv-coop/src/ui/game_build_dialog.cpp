// ui/game_build_dialog.cpp -- see ui/game_build_dialog.h.

#include "ui/game_build_dialog.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/game_build/game_build.h"
#include "coop/net/protocol.h"
#include "coop/version.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ui/native_dialog.h"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <atomic>
#include <string>
#include <thread>
#include <utility>

namespace ui::game_build_dialog {
namespace {

namespace GB = coop::game_build;
namespace ND = ui::native_dialog;

// Armed by the boot thread, opened on the game thread once Init has run: the boot thread arms the popup before the
// interface language is loaded, and the text is composed in the player's language.
std::atomic<bool> g_armed{false};
std::atomic<bool> g_inited{false};
// [dev] game_build_dialog_continue: the popup is answered Continue, through the answer's own handler, instead of shown.
std::atomic<bool> g_autoContinue{false};
bool g_answered = false;   // game thread: Continue ran, or the dev knob answered
// One page-open in flight: a second click while the browser starts opens nothing more.
std::atomic<bool> g_opening{false};

void Continue() {
    GB::Acknowledge();
    g_answered = true;
    UE_LOGI("game_build_dialog: answered Continue anyway -- not asked again for this game build");
}

// The releases page, on a worker of its own: a browser's start can take a moment, and the click that asked for it
// must not wait for it. ShellExecute wants COM initialized on its thread, apartment-threaded.
void OpenReleasesPage() {
    if (g_opening.exchange(true, std::memory_order_acq_rel)) return;
    std::thread([] {
        // An exception escaping a detached thread is std::terminate, and the latch must clear on every path.
        try {
            const std::string url = std::string("https://") + coop::net::kReleasesUrl;
            const std::wstring wurl(url.begin(), url.end());  // ASCII
            const HRESULT com = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            const INT_PTR r = reinterpret_cast<INT_PTR>(
                ::ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL));
            if (SUCCEEDED(com)) ::CoUninitialize();
            if (r <= 32)
                UE_LOGW("game_build_dialog: opening %s failed (ShellExecuteW %lld)", url.c_str(),
                        static_cast<long long>(r));
            else
                UE_LOGI("game_build_dialog: opened %s", url.c_str());
        } catch (const std::exception& e) {
            UE_LOGW("game_build_dialog: opening the releases page stopped on an exception: %s", e.what());
        }
        g_opening.store(false, std::memory_order_release);
    }).detach();
}

// The two sentences of the body, in the player's language: what this Multivoid is made for and what runs,
// then the way out. One msgid per sentence, each argument once (the l10n grammar refuses an argument read twice).
// Returns false when a format was refused (the selftest's question).
bool ComposeBody(GB::Kind kind, const char* display, const char* version, unsigned lastBuild, std::string* out) {
    const std::string build = std::to_string(coop::net::kProtocolVersion);
    const char* target = coop::version::kGameTarget;
    char first[512] = {};
    char second[512] = {};
    int a = 0, b = 0;
    switch (kind) {
    case GB::Kind::Newer:
        a = l10n::Fmt(first, sizeof first,
                      l10n::T("This Multivoid (b%1$s) is made for VOTV %2$s. Your game is VOTV %3$s, a newer version."),
                      build.c_str(), target, display);
        b = l10n::Fmt(second, sizeof second,
                      l10n::T("Multiplayer may not work: you may not see other players, and some features may be "
                              "off. Look for a Multivoid build made for VOTV %1$s."),
                      version);
        break;
    case GB::Kind::Older:
        a = l10n::Fmt(first, sizeof first,
                      l10n::T("This Multivoid (b%1$s) is made for VOTV %2$s. Your game is VOTV %3$s, an older "
                              "version."),
                      build.c_str(), target, display);
        if (lastBuild > 0) {
            const std::string last = std::to_string(lastBuild);
            b = l10n::Fmt(second, sizeof second,
                          l10n::T("Update the game, or use Multivoid b%1$s, the last build for VOTV %2$s."),
                          last.c_str(), version);
        } else {
            b = l10n::Fmt(second, sizeof second, l10n::T("Update the game to VOTV %1$s."), target);
        }
        break;
    case GB::Kind::Untested:
        a = l10n::Fmt(first, sizeof first,
                      l10n::T("This Multivoid (b%1$s) is made for VOTV %2$s. Your game is a version it has not been "
                              "tested on."),
                      build.c_str(), target);
        b = l10n::Fmt(second, sizeof second, "%s",
                      l10n::T("Multiplayer may not work: you may not see other players, and some features may be "
                              "off. Check for a Multivoid update made for your game version."));
        break;
    case GB::Kind::Target:
        return true;  // never armed
    }
    *out = std::string(first) + "\n\n" + second;
    return a >= 0 && b >= 0;
}

std::string Body() {
    const GB::Detected& d = GB::Running();
    std::string body;
    ComposeBody(d.kind, d.row ? d.row->display : "", d.row ? d.row->version : "",
                d.row ? GB::LastBuildFor(d.row->version) : 0, &body);
    return body;
}

void Sync();
ND::Spec Compose();

// The kit closes a dialog before its handler runs; this popup stays up after "Check for an update" (the player may still
// want Continue), so the answer puts it back.
void CheckForUpdate() {
    OpenReleasesPage();
    ND::Open(Compose());
}

ND::Spec Compose() {
    ND::Spec spec;
    spec.tag = "game_build";
    spec.title = l10n::T("Untested game version");
    spec.body.push_back({Body(), ND::Tone::Body});
    spec.body.push_back({l10n::T("You can play anyway. This message will not show again for this game version."),
                         ND::Tone::Detail});
    ND::Button cont;
    cont.label = l10n::T("Continue anyway");
    cont.role = ND::Role::Back;
    cont.onClick = &Continue;
    ND::Button update;
    update.label = l10n::T("Check for an update");
    update.role = ND::Role::Confirm;
    update.onClick = &CheckForUpdate;
    spec.buttons.push_back(std::move(cont));
    spec.buttons.push_back(std::move(update));
    // Taken away by a level travel or the menu going without an answer: the answer is still owed, so ask again. A dialog the
    // kit could not show is not asked again (the kit logged it): the same failure would come back at once.
    spec.onDropped = [](ND::Dropped why) {
        if (why == ND::Dropped::Taken) Sync();
    };
    return spec;
}

// Game thread: open the popup when it is armed, Init has run and it is not answered.
void Sync() {
    if (!g_armed.load(std::memory_order_acquire) || g_answered || ND::IsOpen("game_build")) return;
    if (g_autoContinue.load(std::memory_order_relaxed)) {
        UE_LOGI("game_build_dialog: [dev] game_build_dialog_continue answers for the player");
        Continue();
        return;
    }
    ND::Open(Compose());
}

}  // namespace

void Arm() {
    if (!GB::AnswerOwed()) return;
    g_autoContinue.store(coop::config::ResolveFlag(coop::config_registry::rows::game_build_dialog_continue),
                         std::memory_order_relaxed);
    g_armed.store(true, std::memory_order_release);
    UE_LOGI("game_build_dialog: armed -- the game running is %s", GB::Describe().c_str());
    if (g_inited.load(std::memory_order_acquire)) ue_wrap::game_thread::Post([] { Sync(); });
}

void Init() {
    g_inited.store(true, std::memory_order_release);
    ue_wrap::game_thread::Post([] { Sync(); });
}

bool RunSelftest() {
    int checks = 0, failed = 0;
    auto ok = [&](bool cond, const char* what) {
        ++checks;
        if (!cond) {
            ++failed;
            UE_LOGE("game_build_dialog selftest FAIL: %s", what);
        }
    };
    std::string body;
    ok(ComposeBody(GB::Kind::Newer, "0.10.0", "0.10.0", 0, &body) && !body.empty(),
       "the newer build's text formats");
    ok(ComposeBody(GB::Kind::Older, "0.8.2", "0.8.2", 150, &body) && body.find("b150") != std::string::npos,
       "the older build's text, with its last Multivoid build, formats and names it");
    ok(ComposeBody(GB::Kind::Older, "0.8.2", "0.8.2", 0, &body) && !body.empty(),
       "the older build's text without a last build formats");
    ok(ComposeBody(GB::Kind::Untested, "", "", 0, &body) && !body.empty(), "the untested build's text formats");
    if (failed == 0) UE_LOGI("game_build_dialog selftest: ALL PASS (%d checks)", checks);
    else             UE_LOGE("game_build_dialog selftest: %d/%d FAILED", failed, checks);
    return failed == 0;
}

}  // namespace ui::game_build_dialog
