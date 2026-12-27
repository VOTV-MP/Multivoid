// ui/end_reason_dialog.cpp -- see ui/end_reason_dialog.h.

#include "ui/end_reason_dialog.h"

#include "coop/moderation/moderation.h"
#include "coop/net/end_reason.h"
#include "coop/session/join_progress.h"  // PeekNotice / ClearNotice / SetNoticeListener (the notice owner)
#include "l10n/l10n.h"
#include "ue_wrap/core/game_thread.h"
#include "ui/bug_report_window.h"
#include "ui/native_dialog.h"

#include <cstdio>
#include <string>
#include <utility>

namespace ui::end_reason_dialog {
namespace {

namespace JP = coop::join_progress;
namespace GT = ue_wrap::game_thread;
namespace ND = ui::native_dialog;

const std::string kTag = "end_reason";

// What the dialog now up was built from, so a repeated announcement of the same notice does not rebuild it.
std::string g_shownKey;   // game thread

std::string KeyOf(const JP::Notice& n) {
    return std::to_string(static_cast<int>(n.code)) + (n.afterJoin ? "|1|" : "|0|") + n.detail;
}

void Sync();

// The dialog was removed by a level travel or the menu going without an answer: the notice still stands, so say it again. A
// dialog the kit could not show is not said again (the kit logged it): the same failure would come back at once; the next
// announcement of the notice tries afresh.
void OnDropped(ND::Dropped why) {
    g_shownKey.clear();
    if (why == ND::Dropped::Taken) Sync();
}

// The lines under a kick's, a ban's or the crematorium's sentence. A guest's name and reason arrive apart
// (coop/moderation/moderation.h CloseText) and are written here, in this player's language, each on a line of its own: a
// nickname holds no line break, so none reads as a name and a reason. Returns what stands last, `maker` the line above.
std::string MakerLines(const std::string& detail, std::string& maker) {
    const coop::moderation::CloseParts parts = coop::moderation::ReadCloseText(detail);
    if (parts.maker.empty()) return parts.reason;
    char line[512];
    if (l10n::Fmt(line, sizeof(line), l10n::T("By \"%1$s\""), parts.maker.c_str()) >= 0) maker = line;
    if (parts.reason.empty()) return std::string();
    return l10n::Fmt(line, sizeof(line), l10n::T("Reason: %s"), parts.reason.c_str()) < 0 ? parts.reason : std::string(line);
}

ND::Spec Compose(const JP::Notice& notice) {
    const coop::net::EndReasonInfo& info = coop::net::Describe(notice.code);
    ND::Spec spec;
    spec.tag = kTag;
    // A join that never completed could not connect; a link that ended after it disconnected.
    spec.title = notice.afterJoin ? l10n::T("Disconnected") : l10n::T("Could not connect");
    // The code's own sentence first; the site's text under it when it adds something (the two builds, the host's own
    // words), never the same line twice.
    spec.body.push_back({l10n::T(info.text), ND::Tone::Body});
    // A host whose player limit refused the join sends the number as a machine token; the sentence is written here, in
    // this player's language.
    std::string detail = notice.detail;
    int limit = 0;
    if (notice.code == coop::net::EndReason::HostFull && coop::net::ReadMaxPlayersDetail(notice.detail, limit)) {
        char line[160];
        l10n::Fmt(line, sizeof(line), l10n::T("The host allows %d players."), limit);
        detail = line;
    } else if (notice.code == coop::net::EndReason::KickedByHost || notice.code == coop::net::EndReason::BannedByHost ||
               notice.code == coop::net::EndReason::Cremated) {
        std::string maker;
        detail = MakerLines(notice.detail, maker);
        if (!maker.empty()) spec.body.push_back({maker, ND::Tone::Detail});
    } else if (notice.code == coop::net::EndReason::FilesAway) {
        detail.clear();   // a log's words; the folder's own dialog says why
    }
    if (!detail.empty() && detail != info.text) spec.body.push_back({detail, ND::Tone::Detail});
    // The stable code, so a report names the site without a log.
    char code[256];
    l10n::Fmt(code, sizeof(code), l10n::T("Code %s. Include it in a bug report."), info.id);
    spec.body.push_back({code, ND::Tone::Detail});
    // The report window, with the code and its sentence already written. No key presses it.
    ND::Button report;
    report.label = l10n::T("Report a bug");
    report.role = ND::Role::Aside;
    report.onClick = [prefill = std::string(info.id) + ": " + l10n::T(info.text)] {
        JP::ClearNotice();
        ui::bug_report_window::Open(prefill);
    };
    spec.buttons.push_back(std::move(report));
    ND::Button ok;
    ok.label = l10n::Tc("hud", "OK");
    ok.onClick = [] { JP::ClearNotice(); };   // the dialog is shut before this runs; the notice goes with the answer
    spec.buttons.push_back(std::move(ok));
    spec.onDropped = &OnDropped;
    return spec;
}

// Game thread: bring the dialog in line with the notice.
void Sync() {
    JP::Notice notice;
    if (!JP::PeekNotice(notice)) {
        g_shownKey.clear();
        ND::Close(kTag);
        return;
    }
    const std::string key = KeyOf(notice);
    if (key == g_shownKey && ND::IsOpen(kTag)) return;
    g_shownKey = key;
    ND::Open(Compose(notice));
}

// Any thread (the net pump, the game thread): hand the sync to the game thread.
void OnNoticeChanged() { GT::Post([] { Sync(); }); }

}  // namespace

void Init() { JP::SetNoticeListener(&OnNoticeChanged); }

bool IsOpen() { return JP::NoticePending(); }

}  // namespace ui::end_reason_dialog
