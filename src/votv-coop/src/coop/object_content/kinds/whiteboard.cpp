// coop/object_content/kinds/whiteboard.cpp -- the whiteboard's adapter for the object-content lane (see whiteboard.h): what
// a board is to the lane's sink, its state and its sender, and the claim class the host holds a board's key to.
//
// The board's picture is the PNG of LowEntry's TextureRenderTarget2DToBytes of its render target, 8-bit RGBA at the board's
// own resolution; it goes back on a board with BytesToImage and one K2_DrawTexture into the render target, on the game
// thread, inside the ProcessEvent firewall.

#include "coop/object_content/kinds/whiteboard.h"
#include "whiteboard_detail.h"

#include "coop/interactables/claim_classes.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/net/bulk/bulk_types.h"
#include "coop/object_content/content.h"
#include "coop/object_content/content_dev.h"
#include "coop/object_content/formats/png.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/log.h"

#include <string>
#include <vector>

namespace coop::object_content::whiteboard {
namespace {

namespace WB = ue_wrap::whiteboard_draw;

// The claim class: one board per player (a player's pen-down on a second board is refused until the first picture has
// landed), a board held no longer than 5 minutes before the host asks its holder to finish. The 5 minutes are a product
// number: how long one player may keep a shared board from the others. A holder asked to end has 10 s: the largest board
// picture, (486 * 4 + 1) * 268 + 1 KiB = 522,284 B, takes 2.0 s on the thinnest measured link (256 KiB/s); with the 600 ms
// debounce, the 5-frame settle and a round trip that is about 3 s, and the bound is that with a margin of three. A peer
// whose row the host ended is refused the board again for 30 s.
constexpr uint32_t kAgeCapSec = 300;
constexpr uint32_t kEndBoundSec = 10;
constexpr uint32_t kCooldownSec = 30;

uint32_t RevisionOfClaim(const wchar_t* claimKey) {
    Key key = 0;
    return impl::ParseClaimKey(claimKey, key) ? RevisionOf(kKind, key) : 0;
}

// A key names a board this peer holds, keyed and drawn, and the claimant's player stands within reach of it (the host's
// published view of that player: the same judgement as a picture's admit).
bool ValidateClaim(const wchar_t* claimKey, uint8_t slot) {
    Key key = 0;
    return impl::ParseClaimKey(claimKey, key) && impl::SurfaceOfKey(key) != nullptr && impl::Reaches(slot, key);
}

bool Reaches(int slot, Key key) { return impl::Reaches(slot, key); }

// ---- the adapter ----

bool Facts(Key key, ObjectFacts& out) { return impl::FactsOf(key, out); }

void* Resolve(Key key) { return impl::SurfaceOfKey(key); }

// The writer rule: the claim's holder, as this host's table has it.
bool MayWrite(Key key, int slot) {
    if (dev::Red().holderOff) return true;   // the drill's red (never set in play): the rule is not asked
    wchar_t claimKey[impl::kClaimKeyCap];
    return slot >= 0 && impl::ClaimKeyOf(key, claimKey, impl::kClaimKeyCap) &&
           coop::device_occupancy::HolderOf(claimKey) == static_cast<uint8_t>(slot);
}

// The board is still the one the stream was admitted against: a live surface at the same resolution.
bool Judge(void* obj, const ObjectFacts& admitted) {
    int32_t w = 0, h = 0;
    return WB::ResolutionOf(obj, w, h) && static_cast<uint32_t>(w) == admitted.width && static_cast<uint32_t>(h) == admitted.height;
}

// A canvas is open on the board between the pen-down and its release: the game's own `active` flag.
bool CanvasOpen(void* obj) {
    bool canvas = false, active = false;
    return WB::ReadFlags(obj, canvas, active) && active;
}

bool Capture(void* obj, coop::net::bulk::Bytes& out) {
    // The game's own encoding of a board (whiteboard_C.TextureToString): PNG, quality 1; the quality does not change a byte.
    if (!WB::EncodeBoard(obj, 1, 1, out) || out.empty()) return false;
    impl::NoteCaptured(obj);
    return true;
}

// A board's picture is walked as it is and decoded at the apply: it has no content name and nothing is decoded here.
FormatResult Format(Key, const uint8_t* bytes, size_t len, const ObjectFacts& facts, const Expected&, DecodedPtr&) {
    return formats::WalkPng(bytes, len, facts);
}

ApplyOutcome Apply(void* obj, const Landing& in) {
    int32_t w = 0, h = 0;
    if (!WB::ResolutionOf(obj, w, h) || w <= 0 || h <= 0) return ApplyOutcome::Refused;
    switch (WB::DrawImage(obj, in.bytes, in.len, w, h)) {
    case WB::DrawResult::Drawn:       return ApplyOutcome::Applied;
    case WB::DrawResult::Unavailable:
    case WB::DrawResult::NoCanvas:    return ApplyOutcome::Refused;
    case WB::DrawResult::NoDecode:
    case WB::DrawResult::DrawFailed:  return ApplyOutcome::DecodeFailed;
    }
    return ApplyOutcome::DecodeFailed;
}

}  // namespace

void Install() {
    Adapter a;
    a.kind = kKind;
    a.name = "whiteboard";
    a.directions = coop::net::bulk::kHostToClient | coop::net::bulk::kClientToHost;
    a.facts = &Facts;
    a.reaches = &Reaches;
    a.format = &Format;
    a.resolve = &Resolve;
    a.mayWrite = &MayWrite;
    a.judge = &Judge;
    a.ownsClass = &impl::OwnsClass;
    a.canvasOpen = &CanvasOpen;
    a.capture = &Capture;
    a.apply = &Apply;
    a.claimKeyOf = &impl::ClaimKeyOf;
    a.parseClaimKey = &impl::ParseClaimKey;
    a.hooks.onSendEnd = &impl::OnSendEnd;
    if (!Register(a)) return;

    namespace C = coop::claim_classes;
    C::Rule rule;
    rule.word = L"wb";
    rule.match = C::Match::Prefix;
    // The drill's own numbers (never set in play): a shorter age cap (wb_cap_sec), and the reds that take the cap or the one
    // board a player may hold away.
    const dev::Reds& red = dev::Red();
    rule.maxPerSlot = red.onePerSlotOff ? 0 : 1;
    rule.ageCapSec = red.capOff ? 0 : (red.capSec != 0 ? red.capSec : kAgeCapSec);
    rule.endBoundSec = kEndBoundSec;
    rule.cooldownSec = kCooldownSec;
    rule.revisionOf = &RevisionOfClaim;
    rule.validate = &ValidateClaim;
    C::Register(rule);   // on both roles: the client's registry decides which frees carry a revision
    impl::InstallLane();
}

void Tick(uint64_t nowMs) {
    impl::IndexTick();
    impl::ReachTick(nowMs);
    impl::LaneTick();
}

void SelfTest(const std::function<void(bool, const char*)>& check) { impl::ReachSelfTest(check); }

void OnWorldChange() { impl::ForgetAll(); }

namespace drill {
void* SurfaceOf(Key key) { return impl::SurfaceOfKey(key); }
bool KeyOf(void* surface, Key& out) { return impl::KeyOfSurface(surface, out); }
bool ClaimKeyOf(Key key, wchar_t* out, size_t cap) { return impl::ClaimKeyOf(key, out, cap); }
bool ParseClaimKey(const wchar_t* claimKey, Key& key) { return impl::ParseClaimKey(claimKey, key); }
bool InView(int slot, Key key) { return impl::ViewReaches(slot, key); }
}  // namespace drill

}  // namespace coop::object_content::whiteboard
