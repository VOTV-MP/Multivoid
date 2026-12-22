// coop/net/lobby_announcer_events.cpp -- the events of coop/net/lobby_announcer.h that tell the held join code: a code (or its loss)
// and a failure, and the heartbeat thread's guard. The events call nothing of the create, the heartbeat or the renew, so the files that do call into this one. The list they
// call (heldCodeEvents) is defined in lobby_announcer.cpp, beside the header that declares it.

#include "coop/net/lobby_announcer.h"

#include "ue_wrap/core/log.h"

#include <atomic>
#include <exception>
#include <mutex>
#include <string>

namespace coop::net::lobby {

void LobbyAnnouncer::HeartbeatThread() {
    struct Alive {   // set by whoever started this thread, cleared as it ends, so RetryNow knows whether to start it again
        std::atomic<bool>& flag;
        ~Alive() { flag.store(false, std::memory_order_release); }
    } alive{loopRunning_};
    for (;;) {
        // An exception escaping a thread is std::terminate. The loop starts over instead, one interval later: its state is this
        // object's, and a lobby the master forgot meanwhile is answered to the first beat, which announces it again.
        try {
            HeartbeatLoop();
            return;
        } catch (const std::exception& e) {
            UE_LOGW("lobby: the heartbeat stopped on an exception (%s) -- starting it again", ue_wrap::log::Text(e.what()).c_str());
        } catch (...) {
            UE_LOGW("lobby: the heartbeat stopped on an unknown error -- starting it again");
        }
    }
}

void LobbyAnnouncer::PublishHeld(bool answerOk, bool reachOnly, bool created) {
    HeldCodeEvent ev;
    {
        std::lock_guard<std::mutex> lk(mu_);
        // A lobby that ended since the answer was read has nothing to tell: its end is the session's own edge.
        if (!active_.load()) return;
        // A change of the reach word alone says nothing of the code: while a lost renew's re-create is pending the pair is empty,
        // and an event that carried that emptiness would read as "the master told no code".
        if (!reachOnly) {
            ev.code = request_.heldCode;
            ev.codeTagPresent = !request_.heldCodeTag.empty();
        }
        ev.seq = ++heldSeq_;
        ev.created = created;
        ev.listed = listed_;
    }
    ev.answerOk = answerOk;
    ev.reachOnly = reachOnly;
    ev.reach = reach_.load(std::memory_order_acquire);
    heldCodeEvents.Call(ev);
}

void LobbyAnnouncer::PublishFailure(HeldFailure how, const std::string& refusedWord) {
    HeldCodeEvent ev;
    {
        std::lock_guard<std::mutex> lk(mu_);
        ev.seq = ++heldSeq_;
    }
    ev.answerOk = false;
    ev.failure = how;
    ev.refusedWord = refusedWord;
    ev.reach = reach_.load(std::memory_order_acquire);
    heldCodeEvents.Call(ev);
}

}  // namespace coop::net::lobby
