// coop/props/prop_act_lines.cpp -- see coop/props/prop_act_lines.h.

#include "coop/props/prop_act_lines.h"

#include "coop/notice/hint_feed.h"
#include "coop/net/net_clock.h"
#include "coop/net/protocol.h"
#include "coop/net/session.h"
#include "coop/player/players_registry.h"
#include "coop/requester_feedback/requester_feedback.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/world/votv_lib.h"

#include "l10n/l10n.h"

#include <cstring>
#include <string>

namespace coop::prop_act_lines {
namespace {

// A line is shown at most once per kind per window (D1's shape, remover_request.cpp): the hint feed's own dedupe holds only while
// its row stands, and a player whose popups are off reads these in the chat, which has none.
enum Line : size_t { kLineGone, kLineWrongFamily, kLineHeld, kLineReach, kLineQueueFull, kLineBadReason,
                     kLineNotAsked, kLineNotReady, kLineBusy, kLineDead, kLineSeatTaken, kLineCount };
constexpr uint64_t kShowEveryMs = 5000;
uint64_t g_shownAt[kLineCount] = {};
bool g_shown[kLineCount] = {};

void Show(Line which, const char* line) {
    const uint64_t now = coop::net::NowMs();
    if (g_shown[which] && now - g_shownAt[which] < kShowEveryMs) return;
    g_shown[which] = true;
    g_shownAt[which] = now;
    coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Refusal);
}

// The line a reason says, and the window kind it is shown under; none for a reason that has no line.
struct Said {
    Line which;
    const char* line;
};
bool SaidFor(uint8_t reason, Said& out) {
    switch (static_cast<coop::net::PropActReason>(reason)) {
    case coop::net::PropActReason::Gone:        out = {kLineGone, l10n::T("That item is gone.")}; return true;
    case coop::net::PropActReason::WrongFamily: out = {kLineWrongFamily, l10n::T("You can't do that with this item.")}; return true;
    case coop::net::PropActReason::Held:        out = {kLineHeld, l10n::T("Someone else has that item.")}; return true;
    case coop::net::PropActReason::Reach:       out = {kLineReach, l10n::T("That item is too far away.")}; return true;
    case coop::net::PropActReason::Dead:        out = {kLineDead, l10n::T("You can't do that while you are down.")}; return true;
    case coop::net::PropActReason::QueueFull:   out = {kLineQueueFull, l10n::T("Too many actions at once, try again.")}; return true;
    default:                                    return false;
    }
}

}  // namespace

void ShowRefusal(uint8_t reason) {
    Said said{};
    if (SaidFor(reason, said)) Show(said.which, said.line);
}

uint32_t RefusalSeq(uint16_t requestId) { return 0x80000000u | requestId; }

// The hint is the host's own line, in the host's language (l10n::T on this machine), not the asker's: a known limit of sending
// the text the game's hint seam carries rather than a reason for the asker's machine to word.
void HostRefuse(coop::net::Session& session, uint8_t slot, uint16_t requestId, uint8_t reason) {
    namespace RF = coop::requester_feedback;
    Said said{};
    if (slot == 0 || slot >= coop::net::kMaxPeers || !SaidFor(reason, said)) return;
    if (RF::Refused() || !RF::Ready() || !session.IsSlotWorldReady(slot)) return;   // the asker's own line says it
    void* const local = coop::players::Registry::Get().Local();
    std::wstring text;
    if (!local || !coop::text::FromUtf8Strict(said.line, std::strlen(said.line), &text)) return;
    {
        RF::Scope feedback(slot, RefusalSeq(requestId));
        // Direct, not through the hint feed: inside this requester_feedback::Scope the call goes to the asker. A scope that did not
        // open would put the hint on the host's own screen: only a scope for this slot carries it.
        if (RF::CurrentSlot() == slot) ue_wrap::votv_lib::AddHint(text, 0, local);
    }
    RF::Deny(session, slot);
}

void ShowBadReason() { Show(kLineBadReason, l10n::T("That can't be done right now.")); }
void ShowNotAsked() { Show(kLineNotAsked, l10n::T("The host could not be asked; try again.")); }
void ShowNotReady() { Show(kLineNotReady, l10n::T("Not ready yet, try again in a moment.")); }
void ShowSeatTaken() { Show(kLineSeatTaken, l10n::T("Someone else is sitting there.")); }
void ShowBusy() { Show(kLineBusy, l10n::T("Another player is using that item.")); }

void Forget() {
    for (size_t i = 0; i < kLineCount; ++i) g_shown[i] = false;
}

bool NotReadyShown() { return g_shown[kLineNotReady]; }

}  // namespace coop::prop_act_lines
