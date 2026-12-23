// coop/player_data/slot_pass.h -- every start moves what an older build left in the mod's folder into the
// player data folder (coop/player_data/slot_move.h), on a worker, a slot at a time under that slot's lock
// (coop/player_data/slot_lock.h). Only a slot whose save stands in this SaveGames is moved; where the two
// places are one folder nothing is. The end of the pass, whatever it was, publishes the latch "slots
// settled", which a host start waits for. No engine call and no setting is read here.

#pragma once

#include "coop/player_data/slot_move.h"

#include <atomic>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::player_data {

// What the pass moves, and how.
struct PassInput {
    std::vector<MoveItem> items;
    std::filesystem::path savesDir;  // where a slot's <name>.sav stands
    std::wstring lockScope;          // a selftest's own lock names
    MoveSeams seams;
    bool quiet = false;              // a selftest's: nothing is logged
    char dieAfter = 0;               // [dev] the process ends after this step of a move
    bool onOpenOnly = false;         // [dev] a drill's red arm: nothing moves until a host opens the slot
};

class Latch {
public:
    void Publish() { settled_.store(true, std::memory_order_release); }
    bool Settled() const { return settled_.load(std::memory_order_acquire); }

private:
    std::atomic<bool> settled_{false};
};

// The pass itself, on the caller's thread: every unit, or only the slot `only` names. Publishes `latch`
// on every way out.
void RunPass(const PassInput& input, Latch& latch, const std::wstring* only = nullptr);

// The boot's pass, once per process, on a worker of its own.
void StartPass(PassInput input);

// Any thread: the boot's pass has ended, or will never run.
bool SlotsSettled();

// Held by the task that starts the pass: when it ends with no pass started, a fault or an exception
// included, the latch is published, so no host start waits for a pass that never runs. Every root is then
// answered as after a pass that moved nothing (coop/player_data/slot_move.h RootRule).
struct SettleOnExit {
    SettleOnExit() = default;
    ~SettleOnExit();
    SettleOnExit(const SettleOnExit&) = delete;
    SettleOnExit& operator=(const SettleOnExit&) = delete;
};

// The red arm's move of one slot as a host opens it; a no-op otherwise. After SlotsSettled, with the
// slot's lock held by the caller's thread.
void MoveOnOpen(const std::wstring& slot);

// The slot of the save a host start is made for, empty for a New Game with no file yet. Named on the
// game thread when the start is made, read by the thread that starts the session.
void NameHostedSlot(const std::wstring& slot);
std::wstring HostedSlot();

// Boot selftest: the pass on scratch folders of made-up files in the mod's data folder.
bool RunPassSelftest();

}  // namespace coop::player_data
