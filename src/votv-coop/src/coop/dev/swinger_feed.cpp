// coop/dev/swinger_feed.cpp -- see coop/dev/swinger_feed.h.
//
// A non-lockable lid reads `opened 1` and its spring holds it at the open limit, so a feed that pushes into that limit
// moves nothing: the sign is searched. The first sign ramps slowly from kFeedStart to the cap; each later one ramps
// faster. The door's physics stays on throughout, since the grab's physics handle needs a simulating body. The held-item
// stream then carries the door's motion as it carries any held actor's.

#include "coop/dev/swinger_feed.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/engine.h"
#include "ue_wrap/engine/engine_mainplayer.h"

#include <algorithm>
#include <cmath>

namespace coop::dev {
namespace {

namespace E  = ue_wrap::engine;
namespace PR = ue_wrap::prop;

struct FeedSign { float x, y; };
constexpr FeedSign kSigns[] = {{-1.f, -1.f}, {1.f, -1.f}, {-1.f, 1.f}, {1.f, 1.f}};
constexpr int kSignCount = static_cast<int>(sizeof(kSigns) / sizeof(kSigns[0]));

// The feed starts at kFeedStart per axis and doubles every kFeedEvery* ticks, kFeedDoublings times, to the cap.
constexpr float kFeedStart      = 3.f;
constexpr int   kFeedDoublings  = 11;     // 3 * 2^11 = 6144
constexpr int   kFeedEveryFirst = 30;
constexpr int   kFeedEveryLater = 10;

// Ticks per doubling of the feed on a sign, and ticks the sign runs: the ramp to the cap, then one more doubling's
// worth at the cap.
int FeedEvery(int sign) { return sign == 0 ? kFeedEveryFirst : kFeedEveryLater; }
int FeedTicks(int sign) { return (kFeedDoublings + 1) * FeedEvery(sign); }

}  // namespace

void SwingerFeed::Start(void* door) {
    void* const mesh = PR::GetStaticMesh(door);
    grabRot_ = mesh ? E::GetComponentWorldRotation(mesh) : ue_wrap::FRotator{};
    peakDeg_ = x_ = y_ = 0.f;
    sign_ = signTicks_ = 0;
    swung_ = false;
}

FeedState SwingerFeed::Tick(void* player, void* door) {
    // The feed on this sign now: the ramp, or the value the door turned at once it has.
    if (!swung_) {
        const float mag = (std::min)(kFeedStart * std::exp2(static_cast<float>(signTicks_ / FeedEvery(sign_))),
                                     kFeedStart * std::exp2(static_cast<float>(kFeedDoublings)));
        x_ = kSigns[sign_].x * mag;
        y_ = kSigns[sign_].y * mag;
    }
    int delivered = 0;
    if (!E::BroadcastMainPlayerMouseXY(player, x_, y_, &delivered)) return FeedState::NoDispatcher;
    if (signTicks_ == 0 || signTicks_ % 30 == 0)
        UE_LOGI("%s feed (%+.0f, %+.0f) tick %d: (%.1f, %.1f) ran %d bound entr%s, the door has turned %.1f deg", who_,
                kSigns[sign_].x, kSigns[sign_].y, signTicks_, x_, y_, delivered, delivered == 1 ? "y" : "ies", peakDeg_);
    if (void* mesh = PR::GetStaticMesh(door))
        peakDeg_ = (std::max)(peakDeg_, E::RotatorAngleDeg(E::GetComponentWorldRotation(mesh), grabRot_));
    ++signTicks_;
    if (!swung_ && peakDeg_ >= kSwingDeg) {
        swung_ = true;
        UE_LOGI("%s SWUNG: sign (%+.0f, %+.0f) moved the door %.1f deg at (%.1f, %.1f), tick %d of that sign", who_,
                kSigns[sign_].x, kSigns[sign_].y, peakDeg_, x_, y_, signTicks_);
    }
    if (swung_) return FeedState::Swung;
    if (signTicks_ < FeedTicks(sign_)) return FeedState::Working;
    UE_LOGI("%s sign (%+.0f, %+.0f) did not move the door (peak %.1f deg)", who_, kSigns[sign_].x, kSigns[sign_].y,
            peakDeg_);
    if (sign_ + 1 >= kSignCount) return FeedState::NoSign;
    ++sign_;
    signTicks_ = 0;
    return FeedState::Working;
}

}  // namespace coop::dev
