// ui/screenshot_key.cpp -- see ui/screenshot_key.h.

#include "ui/screenshot_key.h"

#include "coop/input/input_owner.h"
#include "coop/input/key_message.h"
#include "coop/notice/hint_feed.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ui/mod_keys.h"

namespace ui::screenshot_key {
namespace {

Shooter g_shooter = nullptr;   // set at boot, before the window filter
Shots   g_seen;                // game thread

// What the feed says of a picture. Game thread.
void Tell(bool ok, const std::wstring& file) {
    if (ok) {
        ++g_seen.saved;
        g_seen.file = file;
        char line[512];
        l10n::Fmt(line, sizeof(line), l10n::T("Screenshot saved: %1$s"), coop::text::ToUtf8(file).c_str());
        g_seen.line = line;
    } else {
        ++g_seen.failed;
        g_seen.line = l10n::T("Screenshot not saved.");
    }
    coop::hint_feed::Style style;
    style.keep = coop::hint_feed::Keep::Transient;
    coop::hint_feed::Say(g_seen.line, coop::hint_feed::Kind::Confirm, style);
}

// The picture's thread is done.
void Taken(bool ok, const std::wstring& file) {
    ue_wrap::game_thread::Post([ok, file] { Tell(ok, file); });
}

// A press, on the game thread. A picture changes nothing, so only a key that is being typed is refused: a function key is
// taken with a field open, and any key under a join's cover.
void Press(unsigned vk) {
    namespace IO = coop::input::input_owner;
    if (!IO::CoverUp() && IO::CanType(vk) && IO::TextFieldTakes(vk)) {
        ++g_seen.refused;
        return;
    }
    if (!g_shooter || !g_shooter(&Taken)) {
        ++g_seen.refused;
        UE_LOGW("screenshot_key: no picture was started (one is still being taken)");
        return;
    }
    ++g_seen.asked;
}

}  // namespace

void SetShooter(Shooter shooter) { g_shooter = shooter; }

void OnWindowMessage(unsigned msg, uintptr_t wParam, intptr_t lParam) {
    namespace keys = coop::input::key_message;
    const keys::Edge edge = keys::EdgeOf(msg, wParam, lParam);   // no edge for an auto-repeat
    if (!edge.down || !keys::Names(static_cast<int>(ui::mod_keys::ScreenshotVk()), edge.vk)) return;
    const unsigned vk = static_cast<unsigned>(edge.vk);
    ue_wrap::game_thread::Post([vk] { Press(vk); });
}

Shots Seen() { return g_seen; }

}  // namespace ui::screenshot_key
