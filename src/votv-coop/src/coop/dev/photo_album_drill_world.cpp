// coop/dev/photo_album_drill_world.cpp -- see coop/dev/photo_album_drill.h. What a peer reads of its album, the words'
// packing, and the three acts: a photograph, a deletion and a print, each by the game's own call.

#include "photo_album_drill_detail.h"

#include "drill_creature_stage.h"  // PlaceAhead (src-local)

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/dev/drill_marker.h"
#include "coop/dev/drill_photo.h"
#include "coop/net/session.h"
#include "coop/photo/album_view.h"
#include "coop/player/players_registry.h"
#include "coop/player/slot_count.h"  // kMaxPeers
#include "coop/props/prop_drop_intent.h"

#include "ue_wrap/actors/item_spawn.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/photo_album.h"

#include <windows.h>

#include <vector>

namespace coop::dev::photo_album_drill::detail {
namespace {

namespace PA = ue_wrap::photo_album;
namespace AV = coop::album_view;
namespace DM = coop::dev::drill_marker;

constexpr float kFaxAheadCm = 200.f;  // near enough to each player at the gate for the host to take a guest's print

// FNV-1a over the bytes.
uint32_t Mix(uint32_t h, const void* data, size_t n) {
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 16777619u;
    return h;
}

// The numbers that hold a picture now; false when there is no album.
bool HeldNumbers(std::set<int32_t>& out) {
    std::vector<int32_t> pictures, printed;
    if (!PA::Sizes(pictures, printed)) return false;
    out.clear();
    for (size_t n = 0; n < pictures.size(); ++n)
        if (pictures[n] > 0) out.insert(static_cast<int32_t>(n));
    return true;
}

// The page's slot for `number`. The page is built again by the game's own genPhotos when it holds none: a picture that
// arrived while nobody looked at the photo tab is not on it yet.
void* SlotOf(Act& act, int32_t number) {
    if (void* const slot = PA::PageSlot(number)) return slot;
    const uint64_t now = ::GetTickCount64();
    if (now < act.next) return nullptr;
    act.next = now + 500;
    PA::RefreshPage();
    return PA::PageSlot(number);
}

}  // namespace

uint32_t Token(Word word, int senderSlot, uint32_t value) {
    return (static_cast<uint32_t>(word) << 24) | (static_cast<uint32_t>(senderSlot & 0xFF) << 16) | (value & 0xFFFFu);
}

void Say(coop::net::Session& s, Word word, uint32_t value) {
    const int me = coop::players::Registry::Get().LocalPeerId();
    DM::Send(s, DM::Tag::kPhotoAlbum, Token(word, me, value));
}

void SayTo(coop::net::Session& s, int slot, Word word, uint32_t value) {
    DM::SendToSlot(s, slot, DM::Tag::kPhotoAlbum, Token(word, 0, value));
}

uint32_t LocalReds() {
    const auto bit = [](const coop::config_registry::FlagRow& row, uint32_t red) {
        return coop::config::ResolveFlag(row) ? red : 0u;
    };
    return bit(::coop::config_registry::rows::album_numbers_off, kRedNumbers) |
           bit(::coop::config_registry::rows::album_print_off, kRedPrint) |
           bit(::coop::config_registry::rows::album_fax_off, kRedFax) |
           bit(::coop::config_registry::rows::album_order_off, kRedOrder) |
           bit(::coop::config_registry::rows::album_join_off, kRedJoin) |
           bit(::coop::config_registry::rows::album_header_off, kRedHeader);
}

uint32_t LocalKnobs() {
    return (coop::config::ResolveFlag(::coop::config_registry::rows::album_hold_streams) ? kHoldKnob : 0u) |
           (coop::config::ResolveFlag(::coop::config_registry::rows::album_forge_header) ? kForgeKnob : 0u);
}

Album ReadAlbum(const char* when) {
    Album a;
    a.length = AV::Read().entries;
    uint32_t h = 2166136261u;
    for (int32_t n = 0; n < a.length; ++n) {
        AV::Hashes held;
        if (!AV::HashesOf(n, held) || (!held.picture && !held.printed)) continue;
        a.pictures += held.picture ? 1 : 0;
        a.printed += held.printed ? 1 : 0;
        h = Mix(h, &n, sizeof(n));
        h = Mix(h, &held.picture, sizeof(held.picture));
        h = Mix(h, &held.printed, sizeof(held.printed));
        UE_LOGI("[PHOTO-ALBUM-DRILL] %s: number %d, picture %016llX, printed %016llX", when, n,
                static_cast<unsigned long long>(held.picture), static_cast<unsigned long long>(held.printed));
    }
    a.digest = h;
    UE_LOGI("[PHOTO-ALBUM-DRILL] %s: %d pictures, %d printed copies, %d entries, digest %08X", when, a.pictures, a.printed,
            a.length, a.digest);
    return a;
}

Going Shoot(Act& act, uint32_t slot, const char*& why) {
    bool reloading = false;
    if (!PA::CameraReloading(reloading)) {
        why = "the camera's reload did not read";
        return Going::Failed;
    }
    if (reloading) {  // before the call: the call would take nothing; after it: the picture is not yet in for sure
        why = "the camera to have reloaded";
        return Going::Working;
    }
    if (act.sub == 0) {
        if (!HeldNumbers(act.before)) {
            why = "the album did not read";
            return Going::Failed;
        }
        if (!coop::dev::TakeLocalPhoto(false)) {
            why = "the gamemode's photo did not run";
            return Going::Failed;
        }
        act.sub = 1;
        why = "the new picture to stand in the album";
        return Going::Working;
    }
    std::set<int32_t> now;
    if (!HeldNumbers(now)) {
        why = "the album did not read";
        return Going::Failed;
    }
    act.number = -1;
    for (const int32_t n : now) {
        if (act.before.count(n) != 0) continue;
        const bool own = static_cast<uint32_t>(n) % coop::players::kMaxPeers == slot;
        if (act.number < 0 || own) act.number = n;
        if (own) break;
    }
    if (act.number < 0) {
        why = "the new picture to stand in the album";
        return Going::Working;
    }
    UE_LOGI("[PHOTO-ALBUM-DRILL] photographed: number %d", act.number);
    return Going::Done;
}

Going Delete(Act& act, int32_t number, const char*& why) {
    void* const slot = SlotOf(act, number);
    if (!slot) {
        why = "a slot of the page for the picture to delete";
        return Going::Working;
    }
    if (!PA::PressDelete(slot) || PA::Size(number) != 0) {
        why = "the slot's delete button emptied nothing";
        return Going::Failed;
    }
    UE_LOGI("[PHOTO-ALBUM-DRILL] deleted: number %d", number);
    return Going::Done;
}

Going Print(Act& act, int32_t number, const char*& why) {
    bool printing = false;
    if (!PA::FaxPrinting(printing)) {  // a guest's copy of the host's comes with its join
        why = "a fax to stand in this world";
        return Going::Working;
    }
    if (printing) {
        why = "the fax to be free";
        return Going::Working;
    }
    void* const slot = SlotOf(act, number);
    if (!slot) {
        why = "a slot of the page for the picture to print";
        return Going::Working;
    }
    if (!PA::PressPrint(slot) || PA::PrintedSize(number) == 0) {
        why = "the slot's print button copied nothing";
        return Going::Failed;
    }
    UE_LOGI("[PHOTO-ALBUM-DRILL] printed at the fax: number %d", number);
    return Going::Done;
}

Going StandFax(Act& act, const char*& why) {
    bool printing = false;
    if (PA::FaxPrinting(printing)) return Going::Done;
    why = "the fax to stand in this world";
    if (act.sub != 0) return Going::Working;
    ue_wrap::FVector at{};
    if (!coop::dev::drill_stage::PlaceAhead(coop::players::Registry::Get().Local(), kFaxAheadCm, at)) {
        why = "no place in front of the host for the fax";
        return Going::Failed;
    }
    if (!ue_wrap::item_spawn::Spawn(L"prop_fax_C", at)) {
        why = "the fax was not made";
        return Going::Failed;
    }
    UE_LOGI("[PHOTO-ALBUM-DRILL] a fax was put down in front of the host");
    act.sub = 1;
    return Going::Working;
}

bool Settled(int32_t number, const char*& why) {
    std::vector<void*> prints;
    PA::StandingPrints(number, prints);
    if (prints.empty()) {
        why = "the fax's print to stand here";
        return false;
    }
    for (void* const p : prints)
        if (coop::prop_drop_intent::StateOf(p) == coop::prop_drop_intent::ThrowState::Queued) {
            why = "the print's drop to be decided";
            return false;
        }
    return true;
}

}  // namespace coop::dev::photo_album_drill::detail
