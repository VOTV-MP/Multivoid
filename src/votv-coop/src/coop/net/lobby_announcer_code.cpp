// coop/net/lobby_announcer_code.cpp -- the held join code of coop/net/lobby_announcer.h: the renew that replaces it and the retry of a
// lobby that is not up. The create, the heartbeat and the stop are lobby_announcer.cpp; the events that tell the code are
// lobby_announcer_events.cpp.

#include "coop/net/lobby_announcer.h"

#include "coop/net/http_client.h"
#include "coop/net/master_slots.h"  // ServicesOffFor -- no new contact while online services are off
#include "lobby_announcer_internal.h"  // co-located: IsUnknownSession
#include "json_util.h"  // internal, co-located in src/coop/net/ (not a public API header)
#include "ue_wrap/core/log.h"

#include <mutex>
#include <string>
#include <thread>

namespace coop::net::lobby {

namespace J = coop::net::jsonu;

RenewOutcome LobbyAnnouncer::RenewCode() {
    std::string url, sid, tok;
    uint64_t gen = 0;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (renewing_) return RenewOutcome::Busy;
        if (!active_.load() || sessionId_.empty() || !CodesAllowedFor(request_.masterUrl)) return RenewOutcome::NoLobby;
        url = request_.masterUrl; sid = sessionId_; tok = token_;
        gen = gen_.load();
        renewing_ = true;
    }
    // Taken down on every way out, an exception included: a flag left up answers every later renew Busy.
    struct InFlight {
        LobbyAnnouncer& self;
        ~InFlight() {
            std::lock_guard<std::mutex> lk(self.mu_);
            self.renewing_ = false;
        }
    } inFlight{*this};
    // Outside mu_: a POST never runs under it. Session-owned, as the heartbeat is: the lobby's own request, which the offline
    // switch does not end (and renew is never offered once it is off).
    J::Json b;
    b["sessionId"] = sid;
    b["token"] = tok;
    const http::Response resp = http::Post({"renew", true}, url, "/v1/code/renew", J::Dump(b), 8000);
    std::string code, tag;
    J::Json j;
    const bool answered = resp.ok && resp.status == 200 && J::ParseObject(resp.body, j);
    if (answered) { code = J::Str(j, "code"); tag = J::Str(j, "codeTag"); }
    // The master that restarted answers a renew as it answers a beat: "unknown session". The lobby is re-created at once, as a beat's
    // answer does it, and the pair stays: it is what the create carries back.
    const bool forgotten = IsUnknownSession(resp);
    const bool refused = resp.ok && resp.status >= 400 && resp.status < 500;
    const bool usable = answered && !code.empty() && !tag.empty();
    RenewOutcome outcome = usable ? RenewOutcome::Applied : forgotten ? RenewOutcome::Forgotten
                           : refused ? RenewOutcome::Refused : RenewOutcome::Lost;
    {
        std::lock_guard<std::mutex> lk(mu_);
        // The answer belongs to the lobby that asked. A Stop, a new Host or a re-create since the POST left (each moves the
        // session id or the generation) means the master's word is for a lobby this announcer no longer holds.
        if (!active_.load() || sessionId_ != sid || gen_.load() != gen) {
            UE_LOGI("lobby: a code renew answered for a lobby that is no longer held -- dropped");
            return RenewOutcome::NoLobby;
        }
        if (outcome == RenewOutcome::Applied) {
            request_.heldCode = code;
            request_.heldCodeTag = tag;
        } else if (outcome == RenewOutcome::Lost) {
            // The master may have swapped before the answer was lost, so the old pair may be dead, and a create that carried it
            // would be honoured when its row is gone: the pair is dropped, never kept.
            request_.heldCode.clear();
            request_.heldCodeTag.clear();
        }
    }
    UE_LOGI("lobby: code renew -> %s", outcome == RenewOutcome::Applied ? "new code held"
                                       : outcome == RenewOutcome::Refused ? "refused, the old code stands"
                                       : outcome == RenewOutcome::Forgotten ? "the master forgot the lobby, it is created again"
                                                                            : "answer lost, the pair is dropped and the lobby re-created");
    if (outcome == RenewOutcome::Lost || outcome == RenewOutcome::Forgotten) {
        recreate_.store(true);
        RequestBeat();
    }
    if (outcome == RenewOutcome::Applied || outcome == RenewOutcome::Lost) PublishHeld(outcome == RenewOutcome::Applied);
    return outcome;
}

// MTA's announcer retries by itself: a first announce that times out is tried again five times, five minutes apart, and its push goes
// out every ten minutes, so no operator presses anything (reference/mtasa-blue/Server/mods/deathmatch/utils/CMasterServerAnnouncer.h:48-49,
// :154-181, :96-109). Ours rides the heartbeat thread's own schedule for a lobby the master forgot (30/60/120/240/300 s, HeartbeatLoop),
// since a host without a lobby has no code and is not in the browser. Nothing announces the master coming back, so a timed retry is the
// only shape; Master server and relay going off ends it, because a first create is a new contact.
bool LobbyAnnouncer::KeepTrying(const std::string& masterUrl, const std::string& name, const std::string& world, bool locked,
                                bool listed, int timeoutMs, int directPort, uint64_t sinceGen) {
    if (master_slots::ServicesOffFor(masterUrl)) return false;
    std::lock_guard<std::mutex> tl(threadMu_);
    // A Stop() bumps the generation before it takes threadMu_: a changed one means the session this announce was for has ended.
    if (gen_.load() != sinceGen) return false;
    StopHeartbeatLocked();   // join anything that snuck in since the announce failed
    {
        std::lock_guard<std::mutex> lk(mu_);
        const RelayChoice relay = request_.relay;   // of the announce that failed: the same hosting's
        request_ = AnnounceRequest{masterUrl, name, world, locked, timeoutMs, directPort, std::string(), std::string(), relay};
        sessionId_.clear(); token_.clear(); lobbyId_.clear(); turnCur_.clear(); turnPrev_.clear(); turnUri_.clear();
        codeless_ = false;
        listed_ = listed;
    }
    reach_.store(Reach::Unknown, std::memory_order_release);
    recreate_.store(true);       // the thread's first pass re-creates, after its 30 s wait
    beatNow_.store(false);
    failing_.store(true, std::memory_order_release);
    StartHeartbeatLocked();
    UE_LOGI("lobby: the announce failed -- trying again by itself (30 s, then 60, 120, 240, 300)");
    return true;
}

bool LobbyAnnouncer::RetryNow() {
    std::lock_guard<std::mutex> tl(threadMu_);
    if (!failing_.load(std::memory_order_acquire)) return false;
    recreate_.store(true);   // resets the schedule: the thread re-creates on its next pass, and the wait starts over from 30 s
    beatNow_.store(true);    // ends the wait now
    if (!loopRunning_.load(std::memory_order_acquire)) {
        // The thread ended on a refusal (or on Master server and relay going off): it starts again.
        if (hbThread_.joinable()) hbThread_.join();
        StartHeartbeatLocked();
    }
    UE_LOGI("lobby: asked to announce again now");
    return true;
}

}  // namespace coop::net::lobby
