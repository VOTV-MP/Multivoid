// coop/object_content/kinds/window_grime.cpp -- the bay window's adapter for the object-content lane (see window_grime.h).
//
// The window is one object with one key: the hash of its portable identity, which the draw stream's scan knows. Its picture is the
// 1645 x 512 JPEG of the game's own getCode (LowEntry's TextureRenderTarget2DToBytes of `rt_w`, quality 90), bounded at 512 KB; the walk
// holds a stream to that layout before anything decodes it, and the facts are the game's constant size, so they hold for any key.

#include "coop/object_content/kinds/window_grime.h"

#include "coop/interactables/window_draw_stream.h"
#include "coop/net/bulk/bulk_types.h"
#include "coop/net/net_clock.h"
#include "coop/object_content/content.h"
#include "coop/object_content/formats/jpeg.h"
#include "coop/player/roster.h"
#include "coop/player/slot_count.h"
#include "ue_wrap/actors/whiteboard.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/devices/window_canvas.h"

#include <vector>

namespace coop::object_content::window_grime {
namespace {

namespace WC = ue_wrap::window_canvas;
namespace WS = coop::window_draw_stream;

constexpr uint32_t kWidth = 1645;
constexpr uint32_t kHeight = 512;
// The game's getCode of a dirty window is about 260 KB (a noisy target at quality 90 is the worst case this has to hold): twice that, and
// well under the lane's 2 MiB ceiling.
constexpr uint32_t kBoundBytes = 512u * 1024u;
// The least gap between two asks of one slot the host answers: each is a capture of the target and a picture on the wire.
constexpr uint64_t kWantGapMs = 5000;

ObjectFacts ConstantFacts() {
    ObjectFacts f;
    f.width = kWidth;
    f.height = kHeight;
    f.boundBytes = kBoundBytes;
    return f;
}

bool Facts(Key, ObjectFacts& out) {
    out = ConstantFacts();
    return true;
}

FormatResult Format(Key, const uint8_t* bytes, size_t len, const ObjectFacts& facts, const Expected&, DecodedPtr&) {
    return formats::WalkJpeg(bytes, len, facts);
}

void* Resolve(Key key) {
    const uint64_t mine = WS::WindowKey();
    return mine != 0 && key == mine ? WS::Window() : nullptr;
}

// A stroke session is open on the window (a wipe in progress, or the window's own replay), or a signal plays: a copy never opens another
// canvas while one is open, and the game's own draw refuses while the signal plays.
bool CanvasOpen(void* obj) { return WC::SessionOpen(obj) || WC::IsSignalPlaying(); }

// HOST: the picture is read only while the window is at rest, so it holds every draw the stream numbered up to the seq read with it.
bool CaptureBusy(void* obj) { return CanvasOpen(obj); }

bool Capture(void* obj, coop::net::bulk::Bytes& out) {
    ue_wrap::whiteboard_draw::FlushRenderThread();   // the last draw is on the target before it is read
    std::vector<uint8_t> jpeg;
    if (!WC::ReadPicture(obj, jpeg)) return false;
    out.assign(jpeg.begin(), jpeg.end());
    return !out.empty();
}

// The stream's position at the moment of the capture, on the same game-thread step.
uint32_t StreamRev(Key) { return WS::StatsNow().hostSeq; }

ApplyOutcome Apply(void* obj, const Landing& in) {
    if (!WC::IsWindow(obj)) return ApplyOutcome::Refused;
    // A picture the stream did not ask for (a duplicate of one that landed) is not drawn: it would replace exact pixels with its JPEG.
    if (!WS::AcceptsPicture()) return ApplyOutcome::Applied;
    if (!WC::DrawPicture(obj, in.bytes, in.len)) return ApplyOutcome::DecodeFailed;
    WS::OnPictureApplied(in.rev);
    return ApplyOutcome::Applied;
}

}  // namespace

void Install() {
    Adapter a;
    a.kind = kKind;
    a.name = "window";
    a.directions = coop::net::bulk::kHostToClient;
    a.facts = &Facts;
    a.format = &Format;
    a.resolve = &Resolve;
    a.canvasOpen = &CanvasOpen;
    a.captureBusy = &CaptureBusy;
    a.capture = &Capture;
    a.streamRev = &StreamRev;
    a.apply = &Apply;
    Register(a);
}

void Tick(uint64_t) {
    // A copy held for an open session lands when it closes. The session closes inside the window's own delay, which announces
    // nothing, so this reads its bit (nothing else to take) while a picture is awaited.
    if (!WS::AwaitingPicture()) return;
    void* const win = WS::Window();
    if (win && !CanvasOpen(win)) OnCanvasClosed(kKind, WS::WindowKey());
}

void OnPeerWorldReady(int slot) {
    const uint64_t key = WS::WindowKey();
    if (key == 0) {
        UE_LOGW("object_content: slot %d is world-ready and the window has no key yet: its picture is not queued", slot);
        return;
    }
    QueueBoardTo(slot, kKind, key);
}

void OnWant(int slot, uint64_t key) {
    static uint64_t s_lastMs[coop::players::kMaxPeers] = {};
    static uint64_t s_refused = 0;
    if (!coop::roster::LocalIsHost() || slot < 1 || slot >= coop::players::kMaxPeers) return;
    const uint64_t now = coop::net::NowMs();
    if (key == 0 || key != WS::WindowKey() || (s_lastMs[slot] != 0 && now - s_lastMs[slot] < kWantGapMs)) {
        if (++s_refused <= 3 || s_refused % 20 == 0)
            UE_LOGI("object_content: slot %d's ask for the window's picture refused (#%llu): a repeat inside %llu ms, or not this window's key", slot,
                    static_cast<unsigned long long>(s_refused), static_cast<unsigned long long>(kWantGapMs));
        return;
    }
    s_lastMs[slot] = now;
    QueueBoardTo(slot, kKind, key);
}

void SelfTest(const std::function<void(bool, const char*)>& check) {
    const ObjectFacts facts = ConstantFacts();
    // The smallest picture the walk takes: JFIF, one DQT, the SOF0 of 1645 x 512, one DHT, the SOS, an entropy byte with its stuffed zero,
    // and the EOI at the end.
    std::vector<uint8_t> j = {0xFF, 0xD8, 0xFF, 0xE0, 0x00, 0x07, 'J', 'F', 'I', 'F', 0x00,
                              0xFF, 0xDB, 0x00, 0x03, 0x00,
                              0xFF, 0xC0, 0x00, 0x11, 0x08, 0x02, 0x00, 0x06, 0x6D, 0x03, 0x01, 0x22, 0x00, 0x02, 0x11, 0x01, 0x03, 0x11, 0x01,
                              0xFF, 0xC4, 0x00, 0x03, 0x00,
                              0xFF, 0xDA, 0x00, 0x0C, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3F, 0x00,
                              0x12, 0xFF, 0x00, 0x34,
                              0xFF, 0xD9};
    check(formats::WalkJpeg(j.data(), j.size(), facts) == FormatResult::Ok, "a baseline JPEG of the window's size passes the walk");
    std::vector<uint8_t> wrong = j;
    wrong[24] = 0x07;   // the SOF0's width, low byte
    check(formats::WalkJpeg(wrong.data(), wrong.size(), facts) == FormatResult::Dimensions, "a JPEG of another width is refused as a size");
    std::vector<uint8_t> comment = j;
    comment.insert(comment.begin() + 11, {0xFF, 0xFE, 0x00, 0x02});
    check(formats::WalkJpeg(comment.data(), comment.size(), facts) == FormatResult::AllowList, "a JPEG with a comment segment is not the encoder's");
    std::vector<uint8_t> tail = j;
    tail.push_back(0x00);
    check(formats::WalkJpeg(tail.data(), tail.size(), facts) == FormatResult::Grammar, "a JPEG with a byte after its EOI is refused");
    check(formats::WalkJpeg(j.data(), j.size() - 2, facts) == FormatResult::Grammar, "a JPEG cut before its EOI is refused");
    ObjectFacts small = facts;
    small.boundBytes = 16;
    check(formats::WalkJpeg(j.data(), j.size(), small) == FormatResult::AllowList, "a JPEG over the bound is refused");
}

}  // namespace coop::object_content::window_grime
