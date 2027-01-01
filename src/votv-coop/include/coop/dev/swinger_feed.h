// coop/dev/swinger_feed.h -- [dev] the drag a drill gives a lid its player's hand holds, through the player's
// input_mouseXY dispatcher: the delta ramps on one sign after another until the door has turned, and holds its value
// from then on. Shared by the swinger drill and the two-hands drill. Game thread.

#pragma once

#include "ue_wrap/core/types.h"

namespace coop::dev {

// A door that turned this far from where its drag began has been swung.
inline constexpr float kSwingDeg = 15.f;

enum class FeedState { Working, Swung, NoSign, NoDispatcher };

class SwingerFeed {
public:
    // `who` opens each line the feed logs, the drill's tag and its role; it must outlive the feed.
    explicit SwingerFeed(const char* who) : who_(who) {}

    // Reads where `door` stands and begins the search at the first sign.
    void Start(void* door);

    // One tick of the drag: feeds `player` and reads how far `door` has turned. Swung once it has turned kSwingDeg, and
    // on every tick after that; NoSign on the tick the last sign ran out; NoDispatcher when the dispatcher did not run.
    FeedState Tick(void* player, void* door);

    bool Swung() const { return swung_; }
    float PeakDeg() const { return peakDeg_; }   // the largest angle the door has turned since Start

private:
    const char* who_;
    ue_wrap::FRotator grabRot_{};   // the door's mesh at Start
    float peakDeg_ = 0.f;
    float x_ = 0.f, y_ = 0.f;       // the feed now
    int sign_ = 0, signTicks_ = 0;  // the sign being fed, and how long
    bool swung_ = false;
};

}  // namespace coop::dev
