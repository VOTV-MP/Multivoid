// coop/items/player_profile_notices.cpp -- see coop/items/player_profile_notices.h.

#include "coop/items/player_profile_notices.h"

#include "coop/notice/hint_feed.h"
#include "coop/player/roster_ledger.h"
#include "coop/session/net_pump.h"  // IsWorldSettled
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"

#include <string>

namespace coop::player_profile_notices {
namespace {

unsigned g_emptied = 0;        // bags left empty, not yet said
bool g_unfilledOwed = false;   // a bag the join could not fill, not yet said
bool g_stoppedOwed = false;    // the refusal's line, not yet said
bool g_stoppedLatched = false; // a refusal since the last send that was taken

void Say(const std::string& line) {
    coop::hint_feed::Style st;
    st.delayMs = 5000;  // behind the join's cover, as the own-join line is
    st.keep = coop::hint_feed::Keep::History;
    coop::hint_feed::Say(line, coop::hint_feed::Kind::Notice, st);
}

}  // namespace

void OweBagsEmptied(unsigned n) { g_emptied = n; }

void OweBagUnfilled() { g_unfilledOwed = true; }

void OweSaveStopped() {
    if (g_stoppedLatched) return;
    g_stoppedLatched = true;
    g_stoppedOwed = true;
}

void SaveTaken() {
    g_stoppedLatched = false;
    g_stoppedOwed = false;
}

void SayUnread(int slot, const char* told) {
    char line[640];
    if (l10n::Fmt(line, sizeof(line), told, coop::text::ToUtf8(coop::roster_ledger::DisplayName(slot)).c_str()) >= 0)
        coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::HostNotice);
}

void SayAdopted(const std::wstring& from) {
    char line[640];
    if (l10n::Fmt(line, sizeof(line),
                  l10n::T("This save had no stored inventories of its own. What your guests carry was taken from the save "
                          "\"%s\"."),
                  coop::text::ToUtf8(from).c_str()) >= 0)
        coop::hint_feed::Say(std::string(line), coop::hint_feed::Kind::HostNotice);
}

void SayNotStored() {
    coop::hint_feed::Say(l10n::T("The world is saved, but what your guests carry could not be stored with it. Trying again."),
                         coop::hint_feed::Kind::HostNotice);
}

void SayStored() {
    coop::hint_feed::Say(l10n::T("What your guests carry is stored now."), coop::hint_feed::Kind::HostNotice);
}

void Tick() {
    if ((g_emptied == 0 && !g_unfilledOwed && !g_stoppedOwed) || !coop::net_pump::IsWorldSettled()) return;
    if (g_emptied != 0) {
        const unsigned n = g_emptied;
        g_emptied = 0;
        char line[512];
        if (l10n::Fmt(line, sizeof(line),
                      l10n::Tn("The mod was updated: %u of your bags came back empty. The host keeps your old profile.",
                               "The mod was updated: %u of your bags came back empty. The host keeps your old profile.", n),
                      n) >= 0)
            Say(line);
    }
    if (g_unfilledOwed) {
        g_unfilledOwed = false;
        Say(l10n::T("One of your bags could not be filled when you joined, so what you carry is not being saved this "
                    "session. The host still has it all: rejoin to try again."));
    }
    if (g_stoppedOwed) {
        g_stoppedOwed = false;
        Say(l10n::T("Your bags hold too much for the host to keep, so what you carry is not being saved. Put some of it "
                    "into a container in the world."));
    }
}

void Reset() {
    g_emptied = 0;
    g_unfilledOwed = false;
    SaveTaken();
}

}  // namespace coop::player_profile_notices
