// coop/moderation/host_notice.cpp -- see coop/moderation/host_notice.h.

#include "coop/moderation/host_notice.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/moderation/moderation.h"
#include "coop/net/net_clock.h"
#include "coop/notice/hint_feed.h"
#include "coop/player/roster_ledger.h"
#include "coop/props/prop_drop_intent.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <string>

namespace coop::moderation::host_notice {
namespace {

Counter g_counter;
uint32_t g_told = 0;

// [dev] the drill's red (lightning_red=notice): the row's count is not taken.
bool RedNotice() {
    static const bool red = coop::config::ResolveEnum(::coop::config_registry::rows::lightning_red) == "notice";
    return red;
}

// The row's line on the host's screen, and the same fact in the log with the player's proved id.
void Tell(int slot, Kind kind, int n) {
    const Row& row = RowOf(kind);
    const int minutes = static_cast<int>(row.windowMs / 60000);
    const std::string nick = coop::text::ToUtf8(coop::roster_ledger::DisplayName(slot));
    const std::string id = ProvedIdOf(slot, coop::roster_ledger::Get(slot).playerNo);
    char line[256];
    int written = -1;
    switch (kind) {
    case Kind::Nests:
        written = l10n::Fmt(line, sizeof(line), l10n::T("%1$s laid out %2$d bird nests in %3$d minutes"), nick.c_str(), n,
                            minutes);
        break;
    }
    if (written >= 0) {
        coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::Notice);
        ++g_told;
    }
    UE_LOGI("host_notice: %s (slot %d, id %s) reached %d of row %u in %d minutes", ue_wrap::log::Name(nick).c_str(), slot,
            id.empty() ? "unproved" : id.c_str(), n, static_cast<unsigned>(kind), minutes);
}

// A nest a guest's drop intent birthed. The intent does not say where the nest came from, so one spawned from a menu
// counts as one laid out by hand.
void OnBirth(uint8_t slot, coop::prop_drop_intent::BirthSource source, const std::wstring&, const std::wstring& cls,
             void*) {
    if (source == coop::prop_drop_intent::BirthSource::DropIntent && cls == L"prop_birdnest_C") Count(slot, Kind::Nests);
}

void OnSlotReplaced(int slot, const coop::roster_ledger::Row&, const coop::roster_ledger::Row&) { g_counter.Clear(slot); }

}  // namespace

void Install() {
    static bool installed = false;
    if (installed) return;
    installed = true;
    coop::prop_drop_intent::SubscribeBirthAccepted(&OnBirth);
    coop::roster_ledger::SubscribeSlotReplaced(&OnSlotReplaced);
}

void Count(int slot, Kind kind) {
    UE_ASSERT_GAME_THREAD("moderation::host_notice::Count");
    if (slot <= 0 || !HostedSession() || RedNotice()) return;
    int n = 0;
    if (g_counter.Count(slot, kind, coop::net::NowMs(), n)) Tell(slot, kind, n);
}

namespace dev {
uint32_t Told() { return g_told; }
}  // namespace dev

}  // namespace coop::moderation::host_notice
