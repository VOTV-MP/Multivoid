// coop/dev/photo_album_drill.cpp -- see coop/dev/photo_album_drill.h. The host's script: the run, its waits, the fence a
// step is judged at, the comparison of the albums and the one verdict. The steps are photo_album_drill_steps.cpp, the
// guests' half photo_album_drill_guest.cpp, the reads and the acts photo_album_drill_world.cpp.

#include "coop/dev/photo_album_drill.h"

#include "photo_album_drill_detail.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_waits.h"
#include "coop/net/session.h"
#include "coop/photo/album_view.h"
#include "coop/player/players_registry.h"
#include "coop/session/host_world_settle.h"
#include "coop/session/rig_verdict.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>

namespace coop::dev::photo_album_drill {
namespace host {

Run g;
coop::net::Session* g_session = nullptr;

namespace {

namespace DM = coop::dev::drill_marker;
namespace RV = coop::rig_verdict;
namespace AV = coop::album_view;
using detail::Word;

constexpr const char* kTag = "photo-album";
coop::dev::DrillWaits g_waits{"PHOTO-ALBUM-DRILL"};

// The run's one verdict, and the word that ends the guests.
void End(RV::Outcome o, const char* fmt, ...) {
    if (g.ended) return;
    char text[400] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    RV::Say(kTag, o, "%s", text);
    detail::Say(*g_session, Word::Ended, 0);
    g.ended = true;
}

// The guests' words taken in.
void Read() {
    while (g.read < DM::Count(DM::Tag::kPhotoAlbum)) {
        const uint32_t token = DM::TokenAt(DM::Tag::kPhotoAlbum, g.read++);
        const Word word = static_cast<Word>(token >> 24);
        const int slot = static_cast<int>((token >> 16) & 0xFFu);
        const uint16_t value = static_cast<uint16_t>(token);
        if (slot < 1 || slot > 2) continue;
        Reported& c = g.c[slot];
        switch (word) {
        case Word::Hello: c.hello = true; c.knobs = value; break;
        case Word::Done: c.flags |= value; if (c.pending) --c.pending; break;
        case Word::Number: c.number = value; break;
        case Word::DigestLo: c.digestLo = value; break;
        case Word::DigestHi: c.digestHi = value; break;
        case Word::Pictures: c.pictures = value; break;
        case Word::Printed: c.printed = value; break;
        case Word::Length: c.length = value; break;
        case Word::Standing: c.standing = value; break;
        default: break;
        }
    }
}

// The steps between the guests' join and their leaving need both, but for the rejoin's own leave.
bool NeedsBoth() {
    if (g.step == Step::Together || g.step == Step::Fax || g.step == Step::Held || g.step == Step::Forged) return true;
    return (g.step == Step::Join && g.sub > 0) || (g.step == Step::Rejoin && g.sub > 8);
}

void HostTick(coop::net::Session& s) {
    Read();
    if (g.ended) return;
    if (!g.deadline) g.deadline = ::GetTickCount64() + kActMs;
    if (::GetTickCount64() > g.deadline)
        return Invalid("%s: no event in time, waiting for %s", Name(), g.why);
    if (NeedsBoth() && (!s.IsSlotConnected(1) || !s.IsSlotConnected(2))) return Invalid("a guest left during %s", Name());
    for (int i = 1; i <= 2; ++i)
        if (g.c[i].flags & detail::kFailed)
            return Invalid("guest %d could not do the host's word at %s (its log says why)", i, Name());
    RunStep(s);
}

}  // namespace

const char* Name() { return kSteps[static_cast<size_t>(g.step)]; }

// The rig ends a run whose drill is silent, so a wait is said again.
void Waits(const char* why) {
    g.why = why;
    if (!g_waits.For(why)) return;
    UE_LOGI("[PHOTO-ALBUM-DRILL] at '%s', sub %d, fence %d: words open %d and %d", Name(), g.sub, g.fence,
            g.c[1].pending, g.c[2].pending);
    g_waits.Over();
}

void Invalid(const char* fmt, ...) {
    char text[320] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    End(RV::Outcome::Invalid, "%s", text);
}

bool Judge(uint32_t explains, bool ok, const char* fmt, ...) {
    if (g.ended) return false;
    char text[320] = {};
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    // The first failure ends the run: the steps after it stand on what this one left.
    const coop::dev::DrillReds::Result result = g.reds.Check(Name(), explains, ok, text);
    if (result == coop::dev::DrillReds::Result::Held) return true;
    if (result == coop::dev::DrillReds::Result::Fail) End(RV::Outcome::Fail, "%s: %s", Name(), text);
    else End(RV::Outcome::Fail, "under the red %s, %s: %s", g.reds.List(g.reds.seen).c_str(), Name(), text);
    return false;
}

void Next() {
    g.step = static_cast<Step>(static_cast<int>(g.step) + 1);
    g.sub = g.fence = 0;
    g.act = detail::Act{};
    if (g.step != Step::Count) {
        g.deadline = ::GetTickCount64() + (g.step == Step::Join || g.step == Step::Rejoin ? kJoinMs : kActMs);
        return;
    }
    const uint32_t unseen = g.reds.armed & ~g.reds.seen;
    if (unseen) End(RV::Outcome::Invalid, "the red '%s' was not seen", g.reds.List(unseen).c_str());
    else End(RV::Outcome::Pass, "every step passed");
}

void Go(int sub, uint64_t boundMs) {
    g.sub = sub;
    g.act = detail::Act{};
    g.deadline = ::GetTickCount64() + boundMs;
}

void Send(int slot, Word word, uint32_t value) {
    ++g.c[slot].pending;
    g_waits.Over();
    detail::SayTo(*g_session, slot, word, value);
}

bool Answered(const char* what) {
    if (!g.c[1].pending && !g.c[2].pending) return true;
    Waits(what);
    return false;
}

bool Fenced(uint16_t number) {
    switch (g.fence) {
    case 0:
        Send(1, Word::Quiet, 0);
        Send(2, Word::Quiet, 0);
        g.fence = 1;
        g.deadline = ::GetTickCount64() + kActMs;
        return false;
    case 1: {
        if (!Answered("both guests' ledgers and arrivals")) return false;
        const AV::View view = AV::Read();
        if (!view.ledgersEmpty || view.arrivalsWaiting != 0) {
            Waits("the host's ledgers and arrivals");
            return false;
        }
        UE_LOGI("[PHOTO-ALBUM-DRILL] every ledger is empty and no arrival waits; the host has seen %llu changes",
                static_cast<unsigned long long>(view.changesSeen));
        Send(1, Word::Report, number);
        Send(2, Word::Report, number);
        g.fence = 2;
        g.deadline = ::GetTickCount64() + kActMs;
        return false;
    }
    default:
        if (!Answered("both guests' reports")) return false;
        g.fence = 0;
        return true;
    }
}

bool JudgeAlbums(uint32_t explains, uint16_t number) {
    const detail::Album mine = detail::ReadAlbum(Name());
    if (!Judge(explains, mine.pictures == g.pictures,
               "the host's album holds %d pictures, the step expects %d", mine.pictures, g.pictures) ||
        !Judge(explains, mine.printed == g.printed, "the host's album holds %d printed copies, the step expects %d",
               mine.printed, g.printed))
        return false;
    if (number != detail::kNoNumber) {
        const AV::Prints prints = AV::PrintsOf(number);
        if (!Judge(explains, prints.standing == 1 && prints.showing == 1,
                   "on the host %d prints of picture %u stand and %d show a picture, 1 and 1 expected", prints.standing,
                   number, prints.showing))
            return false;
    }
    for (int i = 1; i <= 2; ++i) {
        const Reported& c = g.c[i];
        const uint32_t digest = c.digestLo | (static_cast<uint32_t>(c.digestHi) << 16);
        if (!Judge(explains,
                   digest == mine.digest && c.pictures == mine.pictures && c.printed == mine.printed &&
                       c.length == mine.length,
                   "guest %d reads %08X, %u pictures, %u printed, %u entries; the host %08X, %d, %d, %d", i, digest,
                   c.pictures, c.printed, c.length, mine.digest, mine.pictures, mine.printed, mine.length))
            return false;
        if (number != detail::kNoNumber &&
            !Judge(explains, c.standing == (1u | (1u << 8)),
                   "on guest %d %u prints of picture %u stand and %u show a picture, 1 and 1 expected", i,
                   c.standing & 0xFFu, number, c.standing >> 8))
            return false;
    }
    return true;
}

}  // namespace host

bool IsEnabled() {
    static const bool s = coop::config::ResolveFlag(::coop::config_registry::rows::photo_album_drill);
    return s;
}

void Tick(coop::net::Session* session) {
    namespace DM = coop::dev::drill_marker;
    using host::g;
    if (!IsEnabled() || !session || !session->running()) return;
    host::g_session = session;
    if (session->role() != coop::net::Role::Host) {
        if (!session->connected()) return;
        if (!g.clientStarted) {
            g.clientStarted = true;
            DM::Enable();
            detail::GuestReset(DM::Count(DM::Tag::kPhotoAlbum));
        }
        detail::GuestTick(*session);
        return;
    }
    if (g.ended) return;
    if (!coop::host_world_settle::Settled()) return host::Waits("the host's world to settle");
    if (!coop::players::Registry::Get().Local()) return host::Waits("the host's body");
    if (!g.started) {
        g.started = true;
        DM::Enable();
        g.read = DM::Count(DM::Tag::kPhotoAlbum);
    }
    host::HostTick(*session);
}

void OnDisconnect() {
    if (!IsEnabled()) return;
    // A host whose last guest left keeps its session and its run: the last step takes a photograph alone.
    auto* const s = host::g_session;
    if (s && s->running() && s->role() == coop::net::Role::Host) return;
    detail::GuestReset(0);
    host::g = host::Run{};
    host::g_session = nullptr;
}

}  // namespace coop::dev::photo_album_drill
