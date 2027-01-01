// coop/dev/desk_stand.h -- [dev] the walk of a drill's player to a stand before a slot of the desk, by the director.
// Game thread.

#pragma once

#include <cstdint>
#include <memory>

namespace coop::director { struct BackgroundWalk; }

namespace coop::dev {

struct DeskStand {
    enum class State : uint8_t { Walking, There, Failed };

    // `tag` as the drill's own lines carry it, without the brackets.
    explicit DeskStand(const char* tag) : tag_(tag) {}

    // One tick of the walk to a stand `distCm` from wire slot `slot`, `sideCm` to the side of it. A desk's slot opens to
    // the back of the desk, so the stand is there, where a drop and a throw can reach it. With no floor or no way there it
    // is on this player's side: the desk is then between the player and the slot, and a throw does not reach.
    State Tick(void* player, int slot, float distCm, float sideCm);

    const char* Why() const { return why_; }  // the failure, once Failed
    void Cancel();                            // the walk is ended, and the next Tick starts a new one

private:
    const char* tag_;
    std::shared_ptr<coop::director::BackgroundWalk> walk_;
    bool ownSide_ = false;  // the open side was given up
    const char* why_ = "";
};

}  // namespace coop::dev
