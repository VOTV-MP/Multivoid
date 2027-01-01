// coop/dev/photo_album_drill_steps.cpp -- see coop/dev/photo_album_drill.h. The host's steps: who acts, what the host's
// album must hold then, and the checks the step alone has. Each step's act is seen done where it was done before the step
// is judged; an act that cannot be done ends the run as INVALID.

#include "photo_album_drill_detail.h"

#include "coop/net/session.h"
#include "coop/photo/album_view.h"
#include "coop/player/roster_ledger.h"
#include "coop/player/slot_count.h"  // kMaxPeers

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/photo_album.h"

namespace coop::dev::photo_album_drill::host {
namespace {

namespace PA = ue_wrap::photo_album;
namespace AV = coop::album_view;
using detail::Going;
using detail::Word;

// An act of the host's own: true once it is done; one that cannot be done ends the run.
bool Did(Going going, const char* why) {
    if (going == Going::Done) return true;
    if (going == Going::Failed) Invalid("%s: the host could not act: %s", Name(), why);
    else Waits(why);
    return false;
}

bool HostShot() {
    const char* why = "the host's photograph";
    const Going going = detail::Shoot(g.act, 0, why);
    return Did(going, why);
}

bool HostDelete(uint16_t number) {
    const char* why = "the host's deletion";
    const Going going = detail::Delete(g.act, number, why);
    return Did(going, why);
}

bool HostPrint(uint16_t number) {
    const char* why = "the host's print";
    const Going going = detail::Print(g.act, number, why);
    return Did(going, why);
}

// A print of `number` stands on the host and on guest two, which was sent the word Stand.
bool PrintOnBoth(uint16_t number) {
    if (AV::PrintsOf(number).standing == 0) {
        Waits("a print of the picture to stand on the host");
        return false;
    }
    return Answered("a print of the picture to stand on guest two");
}

uint64_t RefusedInAll(const AV::View& view) {
    uint64_t all = 0;
    for (const uint64_t n : view.refused) all += n;
    return all;
}

void AloneStep() {
    if (g.sub == 0) {
        // The album's empty end is cut once the host has read it: what is measured after that is what the host adds.
        if (!PA::Ready() || !AV::Read().tailSettled) return Waits("the host's album to be up and its empty end cut");
        const char* why = "the fax";
        const Going fax = detail::StandFax(g.act, why);
        if (!Did(fax, why)) return;
        g.base = detail::ReadAlbum("the host alone, before");
        return Go(1);
    }
    if (g.sub == 1) {
        if (!HostShot()) return;
        g.first = static_cast<uint16_t>(g.act.number);
        return Go(2);
    }
    if (g.sub == 2) {
        if (HostShot()) Go(3);
        return;
    }
    const detail::Album now = detail::ReadAlbum("the host alone, after two photographs");
    if (!Judge(0, now.pictures == g.base.pictures + 2 && now.length == g.base.length + 2,
               "two photographs of a host alone: pictures %d then %d, entries %d then %d", g.base.pictures, now.pictures,
               g.base.length, now.length))
        return;
    g.pictures = now.pictures;
    g.printed = now.printed;
    UE_LOGI("[PHOTO-ALBUM-DRILL] the host alone is done");
    Next();
}

void JoinStep(coop::net::Session& s) {
    if (g.sub == 0) {
        if (!s.IsSlotWorldReady(1) || !s.IsSlotWorldReady(2)) return Waits("both guests' worlds to be ready");
        if (!g.c[1].hello || !g.c[2].hello) return Waits("both guests' first word");
        g.reds.armed = detail::LocalReds() | ((g.c[1].knobs | g.c[2].knobs) & detail::kRedBits);
        UE_LOGI("[PHOTO-ALBUM-DRILL] red arms: %s", g.reds.armed ? g.reds.List(g.reds.armed).c_str() : "none");
        constexpr uint32_t kKnobs = detail::kHoldKnob | detail::kForgeKnob;
        if ((g.c[1].knobs & kKnobs) != kKnobs)
            return Invalid("guest one lacks the drill's knobs, album_hold_streams and album_forge_header");
        return Go(1);
    }
    if (Fenced(detail::kNoNumber) && JudgeAlbums(0, detail::kNoNumber)) Next();
}

// The host and guest one photograph on one word: two numbers, each in its taker's own step, and two pictures more.
void TogetherStep() {
    if (g.sub == 0) {
        g.pictures += 2;
        Send(1, Word::Shoot, 0);
        return Go(1);
    }
    if (g.sub == 1) {
        if (!HostShot()) return;
        g.hostShot = static_cast<uint16_t>(g.act.number);
        return Go(2);
    }
    if (g.sub == 2) {
        if (Answered("guest one's photograph")) Go(3);
        return;
    }
    if (!Fenced(detail::kNoNumber) || !JudgeAlbums(detail::kRedNumbers, detail::kNoNumber)) return;
    if (!Judge(detail::kRedNumbers,
               g.hostShot % coop::players::kMaxPeers == 0 && g.c[1].number % coop::players::kMaxPeers == 1,
               "the two photographs stand under %u (the host's) and %u (guest one's)", g.hostShot, g.c[1].number))
        return;
    Next();
}

// Guest one prints the host's photograph at the fax.
void FaxStep() {
    if (g.sub == 0) {
        g.printed += 1;
        g.prints = AV::PrintsOf(-1).standing;
        Send(1, Word::Print, g.hostShot);
        Send(1, Word::Settle, g.hostShot);
        return Go(1, kPrintMs);
    }
    if (g.sub == 1) {
        if (!Answered("guest one's print to stand and its drop to be decided")) return;
        // A drop of that print went ahead of the answer on the same ordered lane, and the host spawns its copy as it
        // takes the drop: what does not stand here now was never asked for.
        const int standing = AV::PrintsOf(-1).standing;
        if (!Judge(detail::kRedFax, standing > g.prints,
                   "guest one's print stands there; on the host %d printed photographs stand where %d did", standing,
                   g.prints))
            return;
        Send(2, Word::Stand, g.hostShot);
        return Go(2, kPrintMs);
    }
    if (g.sub == 2) {
        if (PrintOnBoth(g.hostShot)) Go(3);
        return;
    }
    if (Fenced(g.hostShot) && JudgeAlbums(detail::kRedPrint | detail::kRedFax, g.hostShot)) Next();
}

// Guest one's pictures do not start while held: one is deleted before it went, and one printed and deleted before it went.
void HeldStep() {
    if (g.sub == 0) {
        g.printed += 1;
        Send(1, Word::Hold, 1);
        Send(1, Word::Shoot, 0);
        return Go(1);
    }
    if (g.sub == 1) {
        if (!Answered("guest one's first held photograph")) return;
        g.gone = g.c[1].number;
        Send(1, Word::Delete, g.gone);
        Send(1, Word::Shoot, 0);
        return Go(2);
    }
    if (g.sub == 2) {
        if (!Answered("guest one's deletion and second held photograph")) return;
        g.kept = g.c[1].number;
        Send(1, Word::Print, g.kept);
        Send(1, Word::Delete, g.kept);
        Send(1, Word::Hold, 0);
        Send(1, Word::Settle, g.kept);
        return Go(3, kPrintMs);
    }
    if (g.sub == 3) {
        if (!Answered("guest one's print, deletion and release, and its print to stand")) return;
        Send(2, Word::Stand, g.kept);
        return Go(4, kPrintMs);
    }
    if (g.sub == 4) {
        if (PrintOnBoth(g.kept)) Go(5);
        return;
    }
    if (!Fenced(g.kept) || !JudgeAlbums(detail::kRedOrder, g.kept)) return;
    if (!Judge(detail::kRedOrder,
               PA::Size(g.gone) == 0 && PA::PrintedSize(g.gone) == 0 && PA::Size(g.kept) == 0 && PA::PrintedSize(g.kept) > 0,
               "on the host number %u holds %d and %d bytes (none expected), number %u holds %d and %d (a print alone)",
               g.gone, PA::Size(g.gone), PA::PrintedSize(g.gone), g.kept, PA::Size(g.kept), PA::PrintedSize(g.kept)))
        return;
    Next();
}

// Guest two leaves, and the host changes the album between the cut of guest two's next save and its world-ready.
void RejoinStep(coop::net::Session& s) {
    if (g.sub == 0) {
        UE_LOGI("[PHOTO-ALBUM-DRILL] guest two may leave now");
        return Go(1, kJoinMs);
    }
    if (!s.IsSlotConnected(1)) return Invalid("guest one left: the run needs --rejoin-role client2");
    if (g.sub == 1) {
        // World-ready is cleared by the slot's teardown, which may come a tick after the connection's end.
        if (s.IsSlotConnected(2) || s.IsSlotWorldReady(2)) return Waits("guest two to leave for its rejoin");
        g.c[2] = Reported{};
        UE_LOGI("[PHOTO-ALBUM-DRILL] guest two is away");
        return Go(2, kJoinMs);
    }
    if (g.sub <= 7 && s.IsSlotWorldReady(2)) return Invalid("guest two was world-ready before the host's acts were done");
    switch (g.sub) {
    case 2:
        if (!AV::HostHoldsCut(2)) return Waits("the host to cut guest two's save");
        g.printed += 1;
        return Go(3);
    case 3:
        if (HostDelete(g.first)) Go(4);
        return;
    case 4:
        if (!HostShot()) return;
        g.late = static_cast<uint16_t>(g.act.number);
        return Go(5);
    case 5:
        if (HostPrint(g.late)) Go(6);
        return;
    case 6:
        if (HostDelete(g.late)) Go(7);
        return;
    case 7:  // the photograph waits for the camera's reload by itself
        if (!HostShot()) return;
        g.newest = static_cast<uint16_t>(g.act.number);
        return Go(8, kJoinMs);
    case 8:
        if (!s.IsSlotWorldReady(2) || !g.c[2].hello) return Waits("guest two's world and its first word");
        return Go(9);
    default:
        if (Fenced(detail::kNoNumber) && JudgeAlbums(detail::kRedJoin, detail::kNoNumber)) Next();
        return;
    }
}

// Guest one sends one of its pictures again, under a free number of its own, with another header.
void ForgedStep() {
    constexpr int kHeader = static_cast<int>(coop::album_host::Refusal::Header);
    if (g.sub == 0) {
        const AV::View view = AV::Read();
        g.header = view.refused[kHeader];
        g.refused = RefusedInAll(view);
        g.entries = view.entries;
        Send(1, Word::Forge, 0);
        return Go(1);
    }
    if (g.sub == 1) {
        if (!Answered("guest one to send the forged picture")) return;
        // Its stream is on no ledger: the host's own judgement of it is the event, a refusal counted or a picture in.
        const AV::View view = AV::Read();
        if (RefusedInAll(view) == g.refused && view.entries == g.entries && view.arrivalsWaiting == 0)
            return Waits("the host to judge the forged picture");
        return Go(2);
    }
    if (!Fenced(detail::kNoNumber)) return;
    const unsigned long long counted = AV::Read().refused[kHeader] - g.header;
    const int pictures = detail::ReadAlbum("the host, after the forged picture").pictures;
    if (!Judge(detail::kRedHeader, counted == 1 && pictures == g.pictures,
               "the host counted %llu refusals for the header (1 expected) and holds %d pictures (%d expected)", counted,
               pictures, g.pictures))
        return;
    if (JudgeAlbums(detail::kRedHeader, detail::kNoNumber)) Next();
}

// The host deletes the album's last picture and both guests leave by themselves; the host, alone again, cuts the album's
// empty end, which that picture's entry now is, and then photographs.
void LeaveStep(coop::net::Session& s) {
    if (g.sub == 0) {
        if (!HostDelete(g.newest)) return;
        g.pictures -= 1;
        detail::SayTo(s, 1, Word::Quit, 0);
        detail::SayTo(s, 2, Word::Quit, 0);
        return Go(1);
    }
    if (g.sub == 1) {
        for (int i = 1; i < coop::players::kMaxPeers; ++i)
            if (coop::roster_ledger::Occupied(i)) return Waits("both guests to be gone");
        if (!AV::Read().tailSettled) return Waits("the host to cut the album's empty end");
        g.base = detail::ReadAlbum("the host, both guests gone");
        if (!Judge(0, g.base.length <= g.newest, "the album's empty end is cut: %d entries after the last picture, %u, was deleted",
                   g.base.length, g.newest))
            return;
        return Go(2);
    }
    if (g.sub == 2) {
        if (HostShot()) Go(3);
        return;
    }
    const detail::Album now = detail::ReadAlbum("the host alone again, after a photograph");
    if (!Judge(0, now.pictures == g.pictures + 1 && now.length == g.base.length + 1,
               "the host alone again: %d pictures (%d expected), entries %d then %d", now.pictures, g.pictures + 1,
               g.base.length, now.length))
        return;
    Next();
}

}  // namespace

void RunStep(coop::net::Session& s) {
    switch (g.step) {
    case Step::Alone: return AloneStep();
    case Step::Join: return JoinStep(s);
    case Step::Together: return TogetherStep();
    case Step::Fax: return FaxStep();
    case Step::Held: return HeldStep();
    case Step::Rejoin: return RejoinStep(s);
    case Step::Forged: return ForgedStep();
    case Step::Leave: return LeaveStep(s);
    default: return;
    }
}

}  // namespace coop::dev::photo_album_drill::host
