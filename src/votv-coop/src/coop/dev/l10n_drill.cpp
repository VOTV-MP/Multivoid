// coop/dev/l10n_drill.cpp -- see coop/dev/l10n_drill.h.

#include "coop/dev/l10n_drill.h"

#include "coop/notice/hint_feed.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/session.h"
#include "coop/session/net_pump.h"  // HasAnnouncedWorldReady
#include "coop/session/player_handshake.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ui/dev_menu.h"
#include "ui/imgui_overlay.h"

#include "ue_wrap/core/log.h"

#include <cstring>
#include <functional>
#include <string>

namespace coop::dev::l10n_drill {
namespace {

enum class Expect : uint8_t { Off, Translated, English };

Expect ExpectNow() {
    static const Expect e = [] {
        const std::string v = coop::config::ResolveEnum(::coop::config_registry::rows::l10n_drill);
        return v == "translated" ? Expect::Translated
             : v == "english"    ? Expect::English
                                 : Expect::Off;
    }();
    return e;
}

const char* ExpectName() { return ExpectNow() == Expect::Translated ? "translated" : "english"; }

enum class Step : uint8_t { WaitWorld, OpenPane, WaitPane, WaitJoinLine, Done };
Step g_step = Step::WaitWorld;
bool g_menuOpened = false;

// The join line each role composes, as player_handshake looks it up: the host's names the client
// that joined, the client's the host whose game it joined.
constexpr const char* kHostJoinLine = "%1$s joined the game";
constexpr const char* kClientJoinLine = "Joined %1$s's game";

void CloseMenu() {
    if (!g_menuOpened) return;
    ui::imgui_overlay::SetVisible(false);
    g_menuOpened = false;
}

// Which form of the join line the hint feed raised: the line is a presence row of its own, so a row's text
// is the whole line. Waiting for either exact form is the readiness (the "connecting" line names the
// same peer and must not count), and which one arrived is the verdict on the line's composition.
enum class Line : uint8_t { None, English, Translated };
Line JoinLineInFeed(const char* msgid, const std::string& nick) {
    char english[256], translated[256];
    if (nick.empty() || l10n::Fmt(english, sizeof(english), msgid, nick.c_str()) < 0) return Line::None;
    const char* tr = l10n::T(msgid);
    const bool differs = tr != msgid && l10n::Fmt(translated, sizeof(translated), tr, nick.c_str()) >= 0 &&
                         std::strcmp(translated, english) != 0;
    Line seen = Line::None;
    coop::hint_feed::ForEachEmitted([&](const coop::hint_feed::EmittedRow& r) {
        if (differs && r.text == translated) seen = Line::Translated;
        else if (seen == Line::None && r.text == english) seen = Line::English;
    });
    return seen;
}

// The F1 sub the drill opens, and whether it has already asked the pack if it can judge `translated`.
constexpr const char* kSubProbe = "Myself";
bool g_packAsked = false;
bool g_packInvalid = false;

// `translated` is judged on three lines; a pack that holds no reviewed translation of one of them (a
// fuzzy draft or an empty entry never loads) shows English there and would FAIL the run for a pack
// fact, not a defect. Asked before any menu opens, from the table the lookups read, marking nothing.
// An English interface (no pack active) is the arm's red and stays a FAIL.
bool PackCanJudge(bool isHost) {
    const char* locale = l10n::ActiveLocale();
    if (!locale[0]) return true;
    const char* joinMsgid = isHost ? kHostJoinLine : kClientJoinLine;
    std::string missing;
    auto note = [&missing](const char* what) {
        if (!missing.empty()) missing += ", ";
        missing += what;
    };
    if (!l10n::HasTranslation(nullptr, kSubProbe)) note(kSubProbe);
    // The join line is judged by its text in the feed, so a translation that keeps the English words reads as English
    // there too. Its lookup marks it found, which nothing judges: the feed decides that line.
    if (!l10n::HasTranslation(nullptr, joinMsgid) || std::strcmp(l10n::T(joinMsgid), joinMsgid) == 0) note("the join line");
    if (missing.empty()) return true;
    UE_LOGW("[L10N-DRILL] INVALID expect=translated locale=%s -- this pack cannot judge translated: %s have no "
            "reviewed translation (a fuzzy draft, an empty entry or the English kept shows English)", locale, missing.c_str());
    return false;
}

// Where the probed sub sits for this peer.
const char* CategoryOf(bool isHost) { return isHost ? "Host tools" : "Player tools"; }

void Judge(Line join) {
    int found = 0;
    const char* firstMissing = nullptr;
    const char* firstFound = nullptr;
    if (l10n::WasFound(nullptr, kSubProbe)) {
        ++found;
        firstFound = kSubProbe;
    } else {
        firstMissing = kSubProbe;
    }
    if (join == Line::Translated) ++found;
    else if (!firstMissing) firstMissing = "the join line";
    if (join == Line::Translated && !firstFound) firstFound = "the join line";
    constexpr int kProbes = 2;
    const char* locale = l10n::ActiveLocale();
    g_step = Step::Done;
    if (ExpectNow() == Expect::Translated && found != kProbes) {
        UE_LOGW("[L10N-DRILL] FAIL expect=translated locale=%s missing=%s", locale[0] ? locale : "-", firstMissing);
        return;
    }
    if (ExpectNow() == Expect::English && (locale[0] || found != 0)) {
        UE_LOGW("[L10N-DRILL] FAIL expect=english locale=%s found=%s", locale[0] ? locale : "-",
                firstFound ? firstFound : "-");
        return;
    }
    UE_LOGI("[L10N-DRILL] DONE expect=%s locale=%s found=%d/%d distinct=%zu", ExpectName(), locale[0] ? locale : "-",
            found, kProbes, l10n::FoundCount());
}

}  // namespace

void Tick(coop::net::Session* session) {
    if (ExpectNow() == Expect::Off || g_step == Step::Done || !session || !session->running()) return;
    const bool isHost = session->role() == coop::net::Role::Host;
    if (g_step == Step::WaitWorld && ExpectNow() == Expect::Translated && !g_packAsked) {
        g_packAsked = true;
        g_packInvalid = !PackCanJudge(isHost);
    }
    if (g_packInvalid) {
        g_step = Step::Done;
        return;
    }
    switch (g_step) {
    case Step::WaitWorld:
        if (isHost ? !session->IsSlotWorldReady(1) : !coop::net_pump::HasAnnouncedWorldReady()) return;
        ui::imgui_overlay::SetVisible(true);
        g_menuOpened = true;
        g_step = Step::OpenPane;
        return;
    case Step::OpenPane:
        ui::dev_menu::RequestSelect(CategoryOf(isHost), kSubProbe);
        g_step = Step::WaitPane;
        return;
    case Step::WaitPane:
        if (!ui::dev_menu::DrawnSelection(CategoryOf(isHost), kSubProbe)) return;
        CloseMenu();
        g_step = Step::WaitJoinLine;
        return;
    case Step::WaitJoinLine: {
        const std::wstring other = coop::player_handshake::NicknameForSlot(isHost ? 1 : 0);
        const Line join = JoinLineInFeed(isHost ? kHostJoinLine : kClientJoinLine, coop::text::ToUtf8(other));
        if (join == Line::None) return;
        Judge(join);
        return;
    }
    case Step::Done:
        return;
    }
}

void OnDisconnect() {
    CloseMenu();
    g_step = g_packInvalid ? Step::Done : Step::WaitWorld;
}

}  // namespace coop::dev::l10n_drill
