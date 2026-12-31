// coop/object_content/kinds/paper_drawable.cpp -- the drawable paper's adapter for the object-content lane (see
// paper_drawable.h): what a paper is to the lane's sink, its state and its sender, and the claim class the host holds a paper's
// key to.
//
// A paper's picture is the PNG of LowEntry's TextureRenderTarget2DToBytes of its render target `rt`, 8-bit RGBA at 210 x 128; it
// goes back on a paper with BytesToImage and one K2_DrawTexture into `rt`, on the game thread, inside the ProcessEvent firewall,
// with the blend the game's own redraw of a saved drawing uses.

#include "coop/object_content/kinds/paper_drawable.h"
#include "paper_drawable_detail.h"

#include "coop/interactables/claim_classes.h"
#include "coop/interactables/device_occupancy.h"
#include "coop/net/bulk/bulk_types.h"
#include "coop/object_content/content.h"
#include "coop/object_content/content_dev.h"
#include "coop/object_content/formats/png.h"
#include "coop/player/players_registry.h"
#include "coop/props/prop_drop_intent.h"
#include "ue_wrap/actors/notebook.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/desk/device_screen.h"

#include <algorithm>
#include <string>

namespace coop::object_content::paper_drawable {
namespace {

namespace WB = ue_wrap::whiteboard_draw;
namespace N  = ue_wrap::notebook;
namespace DO = coop::device_occupancy;

// The claim class: no cap on the rows a peer holds and no cooldown (the notebook's), the whiteboard's age cap and its end bound. A
// peer in reach of a paper may claim it without opening any screen (the validator judges existence and reach only), so the row
// ends by age: at the cap the host asks the holder to end, and a holder that stays silent for the bound loses the row. The
// picture's wait behind an earlier picture is covered by the lane's keep bound (kKeepMaxMs in paper_drawable_lane.cpp).
constexpr uint32_t kAgeCapSec = 300;
constexpr uint32_t kEndBoundSec = 10;

// A PNG of 8-bit RGBA, 210 x 128, is at most (210 * 4 + 1) * 128 bytes of rows (each row a filter byte and four bytes a pixel,
// stored) plus the signature, IHDR, IEND and chunk headers; the lane's hard ceiling is 2 MiB.
constexpr uint32_t kBoundBytes = (kWidth * 4u + 1u) * kHeight + impl::kFramingBytes;

uint32_t RevisionOfClaim(const wchar_t* claimKey) {
    Key key = 0;
    return impl::ParseClaimKey(claimKey, key) ? RevisionOf(kKind, key) : 0;
}

// A key names a paper this peer holds, and the claimant's player stands within reach of it (the host's view of that player).
bool ValidateClaim(const wchar_t* claimKey, uint8_t slot) {
    Key key = 0;
    if (!impl::ParseClaimKey(claimKey, key)) return false;
    // A client's new paper is claimed frames after its birth here, its target not made yet: it is a paper all the same.
    void* const paper = dev::Red().newClaimEarly ? impl::PaperOfKey(key) : impl::PaperListed(key);
    return paper != nullptr && impl::Reaches(slot, key);
}

// CLIENT: a paper this player's pencil has just made is not claimed until the host has it (its birth is on its way, or waits here).
bool ClaimWaits(const wchar_t* claimKey) {
    Key key = 0;
    if (dev::Red().newClaimEarly || !impl::ParseClaimKey(claimKey, key)) return false;
    namespace PDI = coop::prop_drop_intent;
    // Its screen opens in the call that makes it, before the index lists it: a paper not listed yet waits as well.
    void* const paper = impl::PaperListed(key);
    return !paper || PDI::StateOf(paper) != PDI::ThrowState::None;
}

// ---- the adapter ----

// A paper's resolution is the game's constant: the Blueprint's CreateRenderTarget2D(this, 210, 128). It depends on no table, so
// the admit on the net thread holds any key to it on every role.
bool Facts(Key, ObjectFacts& out) {
    out = ConstantFacts();
    return true;
}

void* Resolve(Key key) { return impl::PaperOfKey(key); }

// The writer rule: the claim's holder, as this host's table has it, and a client standing within reach of the paper. The
// host's own slot is exempt: its own drawing is applied where it was drawn and never reaches this rule.
bool MayWrite(Key key, int slot) {
    if (slot < 0) return false;
    if (slot == 0) return true;
    if (!dev::Red().holderOff) {   // the drill's red (never set in play): the holder is not asked
        wchar_t claimKey[impl::kClaimKeyCap];
        if (!impl::ClaimKeyOf(key, claimKey, impl::kClaimKeyCap) || DO::HolderOf(claimKey) != static_cast<uint8_t>(slot)) return false;
    }
    return impl::Reaches(slot, key);
}

// HOST, the net thread, under the receiver's table lock: whether `slot` holds the paper's claim in the host's table. The claims
// table is mutex-guarded, so the read is safe off the game thread, and a client that holds nothing is refused at the stream's Begin
// before a byte is buffered or walked. The reach is judged at the apply (MayWrite), where the paper's place can be read.
bool HoldsClaim(int slot, Key key) {
    if (dev::Red().holderOff) return true;   // the drill's red (never set in play): the holder is not asked
    wchar_t claimKey[impl::kClaimKeyCap];
    return slot >= 0 && impl::ClaimKeyOf(key, claimKey, impl::kClaimKeyCap) && DO::HolderOf(claimKey) == static_cast<uint8_t>(slot);
}

// The paper is still the one the stream was admitted for: a live drawable paper and the size the stream was held to.
bool Judge(void* obj, const ObjectFacts& admitted) {
    return N::IsDrawablePaper(obj) && admitted.width == kWidth && admitted.height == kHeight;
}

// A canvas is open on the paper while this peer's screen shows it: the draw widget names its paper in `paperDraw` until its quit.
bool CanvasOpen(void* obj) {
    void* const local = coop::players::Registry::Get().Local();
    void* const widget = local ? ue_wrap::device_screen::ReadActiveInterface(local) : nullptr;
    return widget && N::PaperOf(widget) == obj;
}

bool Capture(void* obj, coop::net::bulk::Bytes& out) {
    void* const rt = N::PaperRt(obj);
    if (!rt) return false;
    WB::FlushRenderThread();   // the last stroke is on the target before it is read
    // The game's own encoding of a render target (LowEntry's PNG, quality 1); the quality does not change a byte.
    return WB::EncodeTarget(rt, 1, 1, out) && !out.empty();
}

FormatResult Format(const uint8_t* bytes, size_t len, const ObjectFacts& facts) {
    return formats::WalkPng(bytes, len, facts);
}

ApplyOutcome Apply(void* obj, const Landing& in) {
    if (!N::IsDrawablePaper(obj)) return ApplyOutcome::Refused;
    // A paper whose BeginPlay never made its target (it began with no index) gets it from the paper's own setup, which makes it
    // only when it is absent.
    if (!N::PaperRt(obj) && !N::PaperSetupRt(obj)) return ApplyOutcome::Refused;
    void* const rt = N::PaperRt(obj);
    if (!rt) return ApplyOutcome::Refused;
    // A paper whose BeginPlay never reached the material gets it as the BeginPlay makes it, so the mesh shows the picture.
    if (!N::PaperMaterial(obj) && !N::PaperSetupMaterial(obj)) {
        static bool said = false;
        if (!said) {
            said = true;
            UE_LOGW("object_content: a paper has a render target and no material, and its material could not be made: the picture "
                    "lands on the target and the mesh shows none (said once)");
        }
    }
    void* const texture = WB::DecodeImage(in.bytes, in.len);
    if (!texture) return ApplyOutcome::DecodeFailed;
    switch (WB::DrawTexture(obj, rt, texture, static_cast<int32_t>(kWidth), static_cast<int32_t>(kHeight), WB::Blend::Masked)) {
    case WB::DrawResult::Drawn:       return ApplyOutcome::Applied;
    case WB::DrawResult::Unavailable:
    case WB::DrawResult::NoCanvas:    return ApplyOutcome::Refused;
    case WB::DrawResult::NoDecode:
    case WB::DrawResult::DrawFailed:  return ApplyOutcome::DecodeFailed;
    }
    return ApplyOutcome::DecodeFailed;
}

}  // namespace

ObjectFacts ConstantFacts() {
    ObjectFacts f;
    f.width = kWidth;
    f.height = kHeight;
    f.boundBytes = std::min<uint32_t>(kBoundBytes, kCeilingBytes);
    return f;
}

void Install() {
    namespace C = coop::claim_classes;
    C::Rule rule;
    rule.word = L"draw";
    rule.match = C::Match::Prefix;
    rule.maxPerSlot = 0;
    rule.ageCapSec = kAgeCapSec;
    rule.endBoundSec = kEndBoundSec;
    rule.cooldownSec = 0;
    rule.revisionOf = &RevisionOfClaim;
    rule.validate = &ValidateClaim;
    rule.waits = &ClaimWaits;
    C::Register(rule);   // on both roles: the client's registry decides which frees carry a revision
    impl::InstallLane();
    // The drill's red (never set in play): this peer does not know kind 2, as a build before it would not.
    if (dev::Red().paperKindOff) {
        UE_LOGI("object_content: [dev] the paper kind (2) is NOT registered on this peer");
        return;
    }
    Adapter a;
    a.kind = kKind;
    a.name = "paper";
    a.directions = coop::net::bulk::kHostToClient | coop::net::bulk::kClientToHost;
    a.facts = &Facts;
    a.reaches = &HoldsClaim;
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
    a.hooks.unchangedSinceOpen = &impl::UnchangedSinceOpen;
    a.hooks.writeWaits = &impl::WriteWaits;
    Register(a);
}

void Tick(uint64_t) {
    impl::IndexTick();
    impl::LaneTick();
}

void SelfTest(const std::function<void(bool, const char*)>& check) {
    impl::ReachSelfTest(check);
    wchar_t claim[impl::kClaimKeyCap];
    Key key = 0;
    check(impl::ClaimKeyOf(0x00ab12cd34ef5678ull, claim, impl::kClaimKeyCap) && std::wstring(claim) == L"draw_00ab12cd34ef5678" &&
              impl::ParseClaimKey(claim, key) && key == 0x00ab12cd34ef5678ull,
          "a paper's claim key round-trips its key");
    check(!impl::ParseClaimKey(L"wb_00ab12cd34ef5678", key) && !impl::ParseClaimKey(L"draw_00ab12cd34ef567", key) &&
              !impl::ParseClaimKey(L"draw_00ab12cd34ef5678x", key) && !impl::ParseClaimKey(L"draw_00AB12cd34ef5678", key),
          "a key that is not a paper's is not parsed");
    // The claim rule, as pure functions: a key of no paper has no revision and no holder to validate.
    check(RevisionOfClaim(L"note_00ab12cd34ef5678") == 0 && RevisionOfClaim(L"draw_zz") == 0,
          "a claim key that is not a paper's carries no revision");
    check(!ValidateClaim(L"draw_zz", 1) && !ValidateClaim(L"wb_00ab12cd34ef5678", 1),
          "a claim of a key that names no paper is refused by the class's validator");
    // The facts are the game's constant: the PNG walk holds a hostile picture to them whatever its key.
    ObjectFacts facts;
    check(Facts(0x1234, facts) && facts.width == kWidth && facts.height == kHeight && facts.boundBytes == kBoundBytes,
          "the paper's facts are 210 x 128 for any key");
}

void OnWorldChange() {
    impl::ForgetAll();
    impl::ForgetPapers();
}

namespace drill {
void* PaperOf(Key key) { return impl::PaperOfKey(key); }
bool KeyOf(void* paper, Key& out) { return impl::KeyOfPaper(paper, out); }
bool ClaimKeyOf(Key key, wchar_t* out, size_t cap) { return impl::ClaimKeyOf(key, out, cap); }
bool ParseClaimKey(const wchar_t* claimKey, Key& key) { return impl::ParseClaimKey(claimKey, key); }
bool InView(int slot, Key key) { return impl::Reaches(slot, key); }
}  // namespace drill

}  // namespace coop::object_content::paper_drawable
