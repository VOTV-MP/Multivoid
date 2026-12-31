// coop/interactables/physmods_judge.h -- the host's half of the modules lane (see physmods_sync.h): a client's ask
// queued, judged on the host's own panel, and answered. Game thread.

#pragma once

#include <cstdint>

namespace coop::net { struct PhysModsStatePayload; }

namespace coop::physmods_judge {

// HOST, once: the queued asks of a slot that leaves are dropped.
void Install();

// HOST: a client's ask. Past its budget or the queue it is answered at once; else it is judged in its turn.
void OnAsk(int senderSlot, const coop::net::PhysModsStatePayload& p);

// HOST, per net pump: the queued asks judged, one at a time.
void Tick();

void OnDisconnect();

// The scope of a module the host is making for a client, a dropped one or an unplug's: the panels' plug functions
// are cancelled inside it. A touch there comes before the module has an id, and its end would leave the client's
// copy unanswered. `on` false makes it nothing.
class MakingModule {
public:
    explicit MakingModule(bool on);
    ~MakingModule();
    MakingModule(const MakingModule&) = delete;
    MakingModule& operator=(const MakingModule&) = delete;
    static bool Active();
private:
    const bool on_;
};

}  // namespace coop::physmods_judge
