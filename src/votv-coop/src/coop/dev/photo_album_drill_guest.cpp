// coop/dev/photo_album_drill_guest.cpp -- see coop/dev/photo_album_drill.h. A guest: the host's words done one at a time
// as a player does them, and what it reads sent back.

#include "photo_album_drill_detail.h"

#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_waits.h"
#include "coop/net/session.h"
#include "coop/photo/album_view.h"
#include "coop/player/players_registry.h"
#include "coop/session/join_progress.h"
#include "coop/session/net_pump.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/photo_album.h"

#include <algorithm>

namespace coop::dev::photo_album_drill::detail {
namespace {

namespace DM = coop::dev::drill_marker;
namespace AV = coop::album_view;

struct Guest {
    uint32_t read = 0, scanned = 0;  // marker counts
    bool helloSent = false, ended = false;
    uint32_t flags = 0;              // of the word being done
    Act act;
};
Guest g;
coop::dev::DrillWaits g_waits{"PHOTO-ALBUM-DRILL"};

// Said when it changes and again every twenty seconds: the rig ends a run whose drill is silent.
void Waiting(const char* why) {
    if (g_waits.For(why)) g_waits.Over();
}

bool Fail(const char* why) {
    UE_LOGW("[PHOTO-ALBUM-DRILL] guest: %s", why);
    g.flags |= kFailed;
    return true;
}

// An act's answer as a word's: true once the word is over.
bool Did(Going going, const char* why) {
    if (going == Going::Done) return true;
    if (going == Going::Failed) return Fail(why);
    Waiting(why);
    return false;
}

// One of the host's words: true once it is done.
bool Do(coop::net::Session& s, Word word, uint32_t value) {
    const char* why = "the host's word";
    const auto number = static_cast<int32_t>(value);
    switch (word) {
    case Word::Shoot: {
        const Going going = Shoot(g.act, coop::players::Registry::Get().LocalPeerId(), why);
        if (going == Going::Done) Say(s, Word::Number, static_cast<uint32_t>(g.act.number));
        return Did(going, why);
    }
    case Word::Print: {
        const Going going = Print(g.act, number, why);
        return Did(going, why);
    }
    case Word::Delete: {
        const Going going = Delete(g.act, number, why);
        return Did(going, why);
    }
    case Word::Hold:
        AV::HoldStreams(value != 0);
        return true;
    case Word::Settle:
        if (Settled(number, why)) return true;
        Waiting(why);
        return false;
    case Word::Stand:
        if (AV::PrintsOf(number).standing > 0) return true;
        Waiting("a print of the picture to stand here");
        return false;
    case Word::Forge:
        return AV::SendForged() || Fail("the forged picture was not sent");
    case Word::Quiet: {
        const AV::View view = AV::Read();
        if (!view.ledgersEmpty || view.arrivalsWaiting != 0) {
            Waiting("this peer's ledgers and arrivals");
            return false;
        }
        UE_LOGI("[PHOTO-ALBUM-DRILL] guest: quiet, %llu changes of the album seen",
                static_cast<unsigned long long>(view.changesSeen));
        return true;
    }
    case Word::Report: {
        if (AV::Read().arrivalsWaiting != 0) {
            Waiting("the arrivals to be written");
            return false;
        }
        const Album album = ReadAlbum("guest, a report");
        Say(s, Word::DigestLo, album.digest & 0xFFFFu);
        Say(s, Word::DigestHi, album.digest >> 16);
        Say(s, Word::Pictures, static_cast<uint32_t>(album.pictures));
        Say(s, Word::Printed, static_cast<uint32_t>(album.printed));
        Say(s, Word::Length, static_cast<uint32_t>(album.length));
        if (value != kNoNumber) {
            const AV::Prints prints = AV::PrintsOf(number);
            UE_LOGI("[PHOTO-ALBUM-DRILL] guest: %d prints of picture %u stand here, %d show a picture", prints.standing,
                    value, prints.showing);
            Say(s, Word::Standing, static_cast<uint32_t>(std::min(prints.standing, 255)) |
                                       (static_cast<uint32_t>(std::min(prints.showing, 255)) << 8));
        }
        return true;
    }
    default: return true;
    }
}

}  // namespace

void GuestTick(coop::net::Session& s) {
    const uint32_t count = DM::Count(DM::Tag::kPhotoAlbum);
    for (; g.scanned < count; ++g.scanned) {
        if (static_cast<Word>(DM::TokenAt(DM::Tag::kPhotoAlbum, g.scanned) >> 24) != Word::Ended) continue;
        g.ended = true;  // the run's end wins over the word being done
        return;
    }
    if (g.ended) return;
    if (!coop::players::Registry::Get().Local() || !coop::net_pump::HasAnnouncedWorldReady() ||
        coop::join_progress::CurrentPhase() != coop::join_progress::Phase::Idle || !ue_wrap::photo_album::Ready()) {
        Waiting("this guest's body, world and album");
        return;
    }
    if (!g.helloSent) {
        g.helloSent = true;
        Say(s, Word::Hello, LocalReds() | LocalKnobs());
    }
    if (g.read >= count) {
        Waiting("the host's next word");
        return;
    }
    const uint32_t token = DM::TokenAt(DM::Tag::kPhotoAlbum, g.read);
    const Word word = static_cast<Word>(token >> 24);
    if (word == Word::Quit) {
        ++g.read;
        coop::net_pump::LeaveToMainMenu(s, "photo album drill: the guest leaves");
        return;  // the teardown has reset this state
    }
    if (!Do(s, word, token & 0xFFFFu)) return;
    g_waits.Over();
    Say(s, Word::Done, g.flags);
    g.flags = 0;
    g.act = Act{};
    ++g.read;
}

void GuestReset(uint32_t fromMarker) {
    g = Guest{};
    g.read = g.scanned = fromMarker;
}

}  // namespace coop::dev::photo_album_drill::detail
