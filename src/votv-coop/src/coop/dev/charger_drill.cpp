// coop/dev/charger_drill.cpp -- see coop/dev/charger_drill.h. The flag, the words between the peers and the verdict.

#include "coop/dev/charger_drill.h"

#include "charger_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>

namespace coop::dev::charger_drill {

namespace {

coop::net::Session* g_session = nullptr;
bool g_installed = false, g_over = false;
uint32_t g_markBase = 0, g_read = 0;

bool Armed() {
    static const bool armed = coop::config::ResolveFlag(::coop::config_registry::rows::charger_drill);
    return armed;
}

bool IsHost() { return g_session && g_session->role() == coop::net::Role::Host; }

const char* Text(detail::Miss m) {
    static const char* const kText[] = {
        "nothing",
        "the guest's world never stood ready",
        "the guest's walk to the host did not arrive",
        "the host never saw the guest's body",
        "the host's own body could not be placed",
        "a charger or a battery could not be spawned",
        "a spawned charger or battery never took an element id",
        "no ground for the charger between the players",
        "the host's hand is not empty",
        "a charger's fields did not read",
        "a player's inventory did not read",
        "the host could not take a battery into its hand",
        "the host's own put did not reach its own charger",
        "the charger's action did not run",
        "the guest's copy of the charger never stood",
        "the guest's ask never ended",
        "the guest did not answer",
        "the guest never held the battery it was given",
        "the guest's commit was not held back",
        "the guest never left",
        "the guest never came back",
        "the guest's world was ready before the host's put",
        "the guest never saw the host's body",
    };
    static_assert(sizeof(kText) / sizeof(kText[0]) == static_cast<size_t>(detail::Miss::Count));
    const auto i = static_cast<size_t>(m);
    return i < static_cast<size_t>(detail::Miss::Count) ? kText[i] : "an unnamed condition";
}

}  // namespace

namespace detail {

uint64_t Now() { return ::GetTickCount64(); }

void Fact(const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[CHARGER] %s", buf);
}

void Send(Word word, uint32_t arg) {
    if (g_session)
        coop::dev::drill_marker::Send(*g_session, coop::dev::drill_marker::Tag::kCharger,
                                      (static_cast<uint32_t>(word) << 24) | (arg & 0x00FFFFFFu));
}

bool NextWord(Word& word, uint32_t& arg) {
    namespace DM = coop::dev::drill_marker;
    if (g_read >= DM::Count(DM::Tag::kCharger) - g_markBase) return false;
    const uint32_t token = DM::TokenAt(DM::Tag::kCharger, g_markBase + g_read);
    ++g_read;
    word = static_cast<Word>(token >> 24);
    arg = token & 0x00FFFFFFu;
    return true;
}

void Invalid(Miss what) {
    if (g_over) return;
    g_over = true;
    Fact("not measured: %s", Text(what));
    if (IsHost()) coop::rig_verdict::Say("charger", coop::rig_verdict::Outcome::Invalid, "%s", Text(what));
    else Send(Word::Missed, static_cast<uint32_t>(what));
}

void Failed(const char* fmt, ...) {
    if (g_over) return;
    g_over = true;
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    Fact("failed: %s", buf);
    coop::rig_verdict::Say("charger", coop::rig_verdict::Outcome::Fail, "%s", buf);
}

void Passed() {
    if (g_over) return;
    g_over = true;
    coop::rig_verdict::Say("charger", coop::rig_verdict::Outcome::Pass, "every check held");
}

bool Over() { return g_over; }

}  // namespace detail

void Install() {
    if (!Armed() || g_installed) return;
    g_installed = true;
    coop::dev::drill_marker::Enable();
    g_markBase = coop::dev::drill_marker::Count(coop::dev::drill_marker::Tag::kCharger);
}

void Tick(coop::net::Session* session) {
    if (!Armed() || !session || !session->running()) return;
    g_session = session;
    Install();
    if (g_over) return;
    // The host goes on while its guest is away (it must see the guest return); the guest needs its host.
    if (IsHost()) detail::HostTick(*session);
    else if (session->connected()) detail::GuestTick(*session);
}

void OnDisconnect() {
    if (!Armed()) return;
    // The host's session lives on when its guest leaves to join again: the steps go on from there.
    if (g_session && g_session->running() && IsHost()) return;
    detail::HostReset();
    detail::GuestReset();
    g_over = false;
    g_markBase = coop::dev::drill_marker::Count(coop::dev::drill_marker::Tag::kCharger);
    g_read = 0;
}

}  // namespace coop::dev::charger_drill
