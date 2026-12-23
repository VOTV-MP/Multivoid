// coop/permissions/rights_told.cpp -- see coop/permissions/rights_told.h. MTA tells a player of a changed right by
// the script that changed it (outputChatBox from the server resource); ours changes by the host's page, so the
// guest's own machine reads the bits and says it.

#include "coop/permissions/rights_told.h"

#include "coop/net/session.h"
#include "coop/net/session_serial.h"
#include "coop/notice/hint_feed.h"
#include "coop/permissions/rights_lines.h"
#include "coop/session/local_grants.h"
#include "coop/session/rig_ready.h"

#include "l10n/l10n.h"
#include "ue_wrap/core/hot_path_guard.h"

#include <cstring>

namespace coop::permissions::rights_told {
namespace {

namespace LG = coop::session::local_grants;
namespace R = coop::permissions::rights;

coop::net::Session* g_session = nullptr;

// What one session has been told. A new session, known by its serial, starts from nothing, so a session that ends
// takes what it was owed with it.
struct Known {
    uint32_t serial = 0;
    bool     joined = false;  // the own world is up
    bool     have = false;    // bits of this session have come
    uint32_t bits = 0;
};
Known g_known;
bool g_off = false;
uint32_t g_devSaid = 0;
std::string g_devLast;

Known& Of(uint32_t serial) {
    if (g_known.serial != serial) g_known = Known{serial};
    return g_known;
}

bool IsGuest() {
    return g_session && g_session->running() && g_session->role() == coop::net::Role::Client;
}

// `fmt` is a translated sentence with one %s, the list of the rights `bits` holds.
std::string Sentence(const char* fmt, uint32_t bits) {
    const std::string list = Phrases(bits);
    char line[1024];
    return l10n::Fmt(line, sizeof(line), fmt, list.c_str()) < 0 ? std::string() : std::string(line);
}

void Say(uint32_t before, uint32_t after, bool atJoin) {
    const R::Change change = R::ChangeOf(before, after);
    if (g_off || (change.given == 0 && change.taken == 0)) return;
    std::string line;
    if (change.given != 0)
        line = Sentence(atJoin ? l10n::T("You may: %s.") : l10n::T("You may now: %s."), change.given);
    if (change.taken != 0) {
        const std::string taken =
            Sentence(atJoin ? l10n::T("You may not: %s.") : l10n::T("You may no longer: %s."), change.taken);
        if (line.empty()) {
            line = taken;
        } else {
            char both[2048];
            if (l10n::Fmt(both, sizeof(both), l10n::T("%1$s %2$s"), line.c_str(), taken.c_str()) >= 0) line = both;
        }
    }
    if (line.empty()) return;
    ++g_devSaid;
    g_devLast = line;
    coop::hint_feed::Say(line, coop::hint_feed::Kind::Notice);
}

void OnBits(uint32_t serial, uint32_t bits) {
    if (!IsGuest()) return;
    Known& k = Of(serial);
    const uint32_t now = bits & R::ToldBits();
    // Before the own world is up nobody would read a line: the bits wait for it. When the world came first, the
    // first bits are told as the join's.
    if (k.joined) Say(k.have ? k.bits : R::UsualBits(), now, !k.have);
    k.bits = now;
    k.have = true;
}

// `joined` is a client's world up with the join cover gone.
void OnMilestone(const char* milestone) {
    if (!milestone || std::strcmp(milestone, "joined") != 0 || !IsGuest()) return;
    Known& k = Of(coop::net::session_serial::Current());
    if (k.joined) return;
    k.joined = true;
    if (k.have) Say(R::UsualBits(), k.bits, true);
}

}  // namespace

void Install(coop::net::Session* session) {
    UE_ASSERT_GAME_THREAD("rights_told::Install");
    g_session = session;
    LG::AddBitsObserver(&OnBits);
    coop::rig_ready::milestones.Add(&OnMilestone);
}

void Append(std::string& list, const char* word) {
    if (list.empty()) {
        list = word;
        return;
    }
    char joined[1024];
    if (l10n::Fmt(joined, sizeof(joined), l10n::T("%1$s, %2$s"), list.c_str(), word) >= 0) list = joined;
}

std::string Phrases(uint32_t bits) {
    std::string list;
    for (const R::Line& line : R::kLines)
        if (line.phrase && (bits & R::BitOf(line))) Append(list, l10n::T(line.phrase));
    return list;
}

void DevSetOff(bool off) { g_off = off; }

uint32_t DevSaidCount() { return g_devSaid; }

std::string DevLastSaid() { return g_devLast; }

}  // namespace coop::permissions::rights_told
