// coop/dev/used_box_probe.cpp -- see coop/dev/used_box_probe.h. The flag, the two watches, the words between the
// peers, what could not be measured and the verdict.

#include "coop/dev/used_box_probe.h"

#include "used_box_probe_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/net/session.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/script_gate.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>

namespace coop::dev::used_box_probe {

namespace {

namespace sg = ue_wrap::script_gate;

UE_FACT_FN(kRowUse, "used_box_probe", L"prop_orderBox_C", L"player_use", Declared);
UE_FACT_FN(kRowGrabbed, "used_box_probe", L"prop_burger_C", L"playerGrabbed", Declared);

constexpr int kTagUse = 1, kTagGrabbed = 2;

coop::net::Session* g_session = nullptr;
bool g_installed = false;
void* g_watched = nullptr;   // compared, never dereferenced
uint32_t g_useEntries = 0, g_grabbedEntries = 0;
uint32_t g_markBase = 0, g_read = 0;
detail::Miss g_miss = detail::Miss::None;

bool Armed() {
    static const bool armed = coop::config::ResolveFlag(::coop::config_registry::rows::used_box_probe);
    return armed;
}

sg::Verdict OnUse(const sg::Call& c) {
    if (c.object == g_watched) ++g_useEntries;
    return sg::Verdict::Run;
}

sg::Verdict OnGrabbed(const sg::Call&) {
    ++g_grabbedEntries;
    return sg::Verdict::Run;
}

const char* Text(detail::Miss m) {
    static const char* const kText[] = {
        "nothing",
        "the guest's world never stood ready",
        "the guest's walk to the host did not arrive",
        "an order box could not be spawned with its order",
        "the guest never had a copy of a box to press",
        "a spawned box or burger never took an element id",
        "a box on the floor never came to rest",
        "the player has no input_alt field",
        "a use-key event did not resolve or did not run",
        "player_use called directly with alt down did not open the box",
        "the player_use watch did not see the direct call",
        "the order box's births could not be measured",
        "a born item never took an element id",
        "the rug could not be laid",
        "the burger could not be spawned",
        "the burger advancement could not be read in the save",
        "progressAdvancement could not be called",
        "a graph entry did not run",
        "the guest did not answer",
        "the host never saw the guest's body",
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
    UE_LOGI("[USED-BOX] %s", buf);
}

void Send(Word word, uint32_t arg) {
    if (g_session)
        coop::dev::drill_marker::Send(*g_session, coop::dev::drill_marker::Tag::kUsedBox,
                                      (static_cast<uint32_t>(word) << 24) | (arg & 0x00FFFFFFu));
}

void SendId(uint32_t index, uint32_t eid) {
    Send(Word::IdLow, (index << 16) | (eid & 0xFFFFu));
    Send(Word::IdHigh, (index << 16) | (eid >> 16));
}

bool NextWord(Word& word, uint32_t& arg) {
    namespace DM = coop::dev::drill_marker;
    if (g_read >= DM::Count(DM::Tag::kUsedBox) - g_markBase) return false;
    const uint32_t token = DM::TokenAt(DM::Tag::kUsedBox, g_markBase + g_read);
    ++g_read;
    word = static_cast<Word>(token >> 24);
    arg = token & 0x00FFFFFFu;
    return true;
}

void Missed(Miss what) {
    Fact("not measured: %s", Text(what));
    if (g_miss == Miss::None) g_miss = what;
    if (g_session && g_session->role() != coop::net::Role::Host) Send(Word::Missed, static_cast<uint32_t>(what));
}

const char* FirstMiss() { return g_miss == Miss::None ? nullptr : Text(g_miss); }

void Verdict() {
    namespace RV = coop::rig_verdict;
    if (const char* const miss = FirstMiss()) RV::Say("used-box", RV::Outcome::Invalid, "%s", miss);
    else RV::Say("used-box", RV::Outcome::Pass, "every reading was taken");
}

void WatchBox(void* box) {
    g_watched = box;
    g_useEntries = 0;
}

uint32_t UseEntries() { return g_useEntries; }
uint32_t GrabbedEntries() { return g_grabbedEntries; }

}  // namespace detail

void Install() {
    if (!Armed() || g_installed || !sg::IsInstalled()) return;
    g_installed = true;
    coop::dev::drill_marker::Enable();
    g_markBase = coop::dev::drill_marker::Count(coop::dev::drill_marker::Tag::kUsedBox);
    const bool use = sg::WatchName(kRowUse, kTagUse, &OnUse, nullptr);
    const bool grabbed = sg::WatchName(kRowGrabbed, kTagGrabbed, &OnGrabbed, nullptr);
    detail::Fact("watches: player_use %s, playerGrabbed %s", use ? "on" : "REFUSED", grabbed ? "on" : "REFUSED");
}

void Tick(coop::net::Session* session) {
    if (!Armed() || !session || !session->connected()) return;
    g_session = session;
    Install();
    if (!g_installed) return;
    if (session->role() == coop::net::Role::Host) detail::HostTick(*session);
    else detail::GuestTick(*session);
}

void OnDisconnect() {
    if (!Armed()) return;
    detail::HostReset();
    detail::GuestReset();
    detail::WatchBox(nullptr);
    g_grabbedEntries = 0;
    g_miss = detail::Miss::None;
    g_markBase = coop::dev::drill_marker::Count(coop::dev::drill_marker::Tag::kUsedBox);
    g_read = 0;
}

}  // namespace coop::dev::used_box_probe
