// coop/dev/opening_drill.cpp -- see coop/dev/opening_drill.h. The flag, the watches, the words between the peers and the
// verdict. While armed, a watch on the profile's progressAchievement cancels every "burgerFinder", so no real
// achievement is given by the drill's burger.

#include "coop/dev/opening_drill.h"

#include "opening_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/world/profile.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>

namespace coop::dev::opening_drill {

namespace {

namespace R = ue_wrap::reflection;
namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowUse, "opening_drill", L"prop_orderBox_C", L"player_use", Declared);
UE_FACT_FN(kRowGrabbed, "opening_drill", L"prop_burger_C", L"playerGrabbed", Declared);
UE_FACT_FN(kRowAward, "opening_drill", L"save_main_C", L"progressAchievement", Declared);

constexpr int kTagUse = 1, kTagGrabbed = 2, kTagAward = 3;
constexpr const wchar_t* kNoSuchAchievement = L"opening_drill_none";   // the game has no row of this name

coop::net::Session* g_session = nullptr;
bool g_installed = false, g_awardWatched = false, g_over = false;
void* g_watched = nullptr;   // compared, never dereferenced
uint32_t g_entries = 0, g_awards = 0, g_seenCalls = 0;
uint32_t g_markBase = 0, g_read = 0;

bool Armed() {
    static const bool armed = coop::config::ResolveFlag(::coop::config_registry::rows::opening_drill);
    return armed;
}

sg::Verdict OnUse(const sg::Call& c) {
    if (c.object == g_watched) ++g_entries;
    return sg::Verdict::Run;
}

sg::Verdict OnGrabbed(const sg::Call& c) {
    if (c.object == g_watched) ++g_entries;
    return sg::Verdict::Run;
}

sg::Verdict OnAward(const sg::Call& c) {
    static R::ParamOffset s_achievement(L"achievement");
    ++g_seenCalls;
    const int32_t off = c.function && c.locals ? s_achievement.Of(c.function) : -1;
    if (off < 0 || !R::NameEquals(*reinterpret_cast<const R::FName*>(c.locals + off), L"burgerFinder"))
        return sg::Verdict::Run;
    ++g_awards;
    detail::Fact("achievement burgerFinder cancelled (#%u)", g_awards);
    return sg::Verdict::Cancel;
}

const char* Text(detail::Miss m) {
    static const char* const kText[] = {
        "nothing",
        "the guest's world never stood ready",
        "the guest's walk to the host did not arrive",
        "the host never saw the guest's body",
        "the achievement watch is not live, so no burger is opened",
        "an order box or a burger could not be spawned",
        "a spawned box or burger never took an element id",
        "the loose box never came to rest",
        "the box or burger to press was not there",
        "the look and the body never took the target together",
        "a use-key event did not resolve or did not run",
        "the tap never entered the box's or burger's verb",
        "the second press never entered player_use",
        "the ask was not pending right after the tap",
        "the guest's ask was never answered",
        "the release never put the copy in the hand",
        "the guest never held every item the host made",
        "a born item never took an element id",
        "the player has no input_alt field",
        "the burger advancement could not be read in the save",
        "the world is not in the story mode",
        "the burger advancement is already one short",
        "the burger advancement could not be brought to one short",
        "the guest did not answer",
        "the burger advancement has no row in the save",
        "the burger advancement is already completed",
        "the host's own body could not be placed",
        "the order box's height could not be read",
        "no free spot for the box or burger beside the guest",
        "the use key's line never met the box",
    };
    static_assert(sizeof(kText) / sizeof(kText[0]) == static_cast<size_t>(detail::Miss::Count));
    const auto i = static_cast<size_t>(m);
    return i < static_cast<size_t>(detail::Miss::Count) ? kText[i] : "an unnamed condition";
}

const char* Text(detail::Fail f) {
    static const char* const kText[] = {
        "nothing",
        "a plain E opened the host's box",
        "Alt+E did not open the host's box",
        "the host's opening did not make two items",
        "the items were born on the guest alone",
        "one tap sent two asks",
        "a plain E asked",
        "the host refused the guest's opening",
        "the host's box or burger stayed after the answer",
        "the host did not make the right number of items",
        "the guest's hand is not empty",
        "the host's count did not move",
        "the guest's own count moved",
        "the host got the achievement",
        "the guest got the achievement for a burger that did not complete it",
        "a plain E opened the box",
        "the opener got no achievement",
        "the opener's achievement was called more than once",
        "the burger did not stay",
        "food was made by the burger that completed the advancement",
        "a heavy box let go still pulls the player",
    };
    static_assert(sizeof(kText) / sizeof(kText[0]) == static_cast<size_t>(detail::Fail::Count));
    const auto i = static_cast<size_t>(f);
    return i < static_cast<size_t>(detail::Fail::Count) ? kText[i] : "an unnamed check";
}

bool IsGuest() { return g_session && g_session->role() != coop::net::Role::Host; }

}  // namespace

namespace detail {

uint64_t Now() { return ::GetTickCount64(); }

void Fact(const char* fmt, ...) {
    char buf[500];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    UE_LOGI("[OPENING] %s", buf);
}

void Send(Word word, uint32_t arg) {
    if (g_session)
        coop::dev::drill_marker::Send(*g_session, coop::dev::drill_marker::Tag::kOpening,
                                      (static_cast<uint32_t>(word) << 24) | (arg & 0x00FFFFFFu));
}

void SendId(uint32_t index, uint32_t eid) {
    Send(Word::IdLow, (index << 16) | (eid & 0xFFFFu));
    Send(Word::IdHigh, (index << 16) | (eid >> 16));
}

bool NextWord(Word& word, uint32_t& arg) {
    namespace DM = coop::dev::drill_marker;
    if (g_read >= DM::Count(DM::Tag::kOpening) - g_markBase) return false;
    const uint32_t token = DM::TokenAt(DM::Tag::kOpening, g_markBase + g_read);
    ++g_read;
    word = static_cast<Word>(token >> 24);
    arg = token & 0x00FFFFFFu;
    return true;
}

void Invalid(Miss what) {
    if (g_over) return;
    g_over = true;
    Fact("not measured: %s", Text(what));
    if (IsGuest()) Send(Word::Missed, static_cast<uint32_t>(what));
    else coop::rig_verdict::Say("opening", coop::rig_verdict::Outcome::Invalid, "%s", Text(what));
}

void Failed(Fail what) {
    if (g_over) return;
    g_over = true;
    Fact("failed: %s", Text(what));
    if (IsGuest()) Send(Word::Failed, static_cast<uint32_t>(what));
    else coop::rig_verdict::Say("opening", coop::rig_verdict::Outcome::Fail, "%s", Text(what));
}

void Passed() {
    if (g_over) return;
    g_over = true;
    coop::rig_verdict::Say("opening", coop::rig_verdict::Outcome::Pass, "every check held");
}

bool Over() { return g_over; }

void WatchTarget(void* actor) {
    g_watched = actor;
    g_entries = 0;
}

uint32_t Entries() { return g_entries; }
uint32_t AwardCalls() { return g_awards; }

// The watch is proven on the call route the mod uses: a progressAchievement of a name the game has no row for does
// nothing in the game, and the watch counts it.
bool AwardWatchLive() {
    if (!g_awardWatched || !sg::IsInstalled() || !sg::IsEnabled() || !sg::NameWatchLive(kRowAward, kTagAward)) return false;
    const uint32_t before = g_seenCalls;
    if (!ue_wrap::profile::ProgressAchievement(kNoSuchAchievement, false)) return false;
    return g_seenCalls > before;
}

}  // namespace detail

void Install() {
    if (!Armed() || g_installed || !sg::IsInstalled()) return;
    g_installed = true;
    coop::dev::drill_marker::Enable();
    g_markBase = coop::dev::drill_marker::Count(coop::dev::drill_marker::Tag::kOpening);
    g_awardWatched = sg::WatchName(kRowAward, kTagAward, &OnAward, nullptr);
    const bool use = sg::WatchName(kRowUse, kTagUse, &OnUse, nullptr);
    const bool grabbed = sg::WatchName(kRowGrabbed, kTagGrabbed, &OnGrabbed, nullptr);
    detail::Fact("watches: progressAchievement %s, player_use %s, playerGrabbed %s", g_awardWatched ? "on" : "REFUSED",
                 use ? "on" : "REFUSED", grabbed ? "on" : "REFUSED");
}

void Tick(coop::net::Session* session) {
    if (!Armed() || !session || !session->connected()) return;
    g_session = session;
    Install();
    if (!g_installed || g_over) return;
    if (session->role() == coop::net::Role::Host) detail::HostTick(*session);
    else detail::GuestTick(*session);
}

void OnDisconnect() {
    if (!Armed()) return;
    detail::HostReset();
    detail::GuestReset();
    detail::WatchTarget(nullptr);
    g_awards = 0;
    g_over = false;
    g_markBase = coop::dev::drill_marker::Count(coop::dev::drill_marker::Tag::kOpening);
    g_read = 0;
}

}  // namespace coop::dev::opening_drill
