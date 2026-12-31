// coop/net/lobby_announcer.cpp -- see coop/net/lobby_announcer.h.

#include "coop/net/lobby_announcer.h"
#include "coop/net/beat_gap.h"

#include "coop/build_trust/build_trust.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/http_client.h"
#include "coop/net/master_slots.h"  // ServicesOffFor -- no new listing while online services are off
#include "coop/net/player_limit.h"  // Max -- the lobby's players_max
#include "coop/session/shutdown.h"
#include "announce_body.h"  // co-located: the facts of a body and its byte budget
#include "ice_config.h"  // co-located: AppliedTurnUser, QueueTurnRenewal
#include "json_util.h"  // internal, co-located in src/coop/net/ (not a public API header)
#include "lobby_announcer_internal.h"  // co-located: IsUnknownSession
#include "lobby_create.h"  // co-located: the create, and what it shares with the beat
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <utility>

namespace coop::net::lobby {
namespace {

namespace J = coop::net::jsonu;

// The build claim (coop/build_trust) is announced as read; the master records it and verifies nothing.
// The master-list reply of MTA's ASE QueryLight carries the build type and number among the
// server's fields (reference/mtasa-blue/Server/mods/deathmatch/logic/ASE.cpp:429-466, pushed at
// reference/mtasa-blue/Server/mods/deathmatch/utils/CMasterServerAnnouncer.h:96-109);
// this one carries the host's whole signed claim.
using coop::build_trust::BuildClaim;
using coop::build_trust::ReadBuildClaim;

// A body that went over its byte budget says so once a hosting; reset by each Host(), which begins one.
std::atomic<bool> g_cutSaid{false};

// The reach word of an answer: the master's own check of this host (server/src/lobby/reach.rs `word`). A word that is
// absent or not one of these is Unknown: an old master says none, and no notice is raised for it.
Reach ReachOf(const J::Json& answer) {
    const std::string w = J::Str(answer, "reach");
    if (w == "checking") return Reach::Checking;
    if (w == "reached") return Reach::Reached;
    if (w == "unreachable") return Reach::Unreachable;
    if (w == "not_registered") return Reach::NotRegistered;
    return Reach::Unknown;
}

// Keeps the word and says each change once, so a run reads when the master reached the host. The word is a state, not a
// secret: no id, no address. True when the word changed.
bool TakeReach(std::atomic<Reach>& slot, Reach now) {
    static const char* const kWords[] = {"unknown", "checking", "reached", "unreachable", "not_registered"};
    if (slot.exchange(now, std::memory_order_acq_rel) == now) return false;
    UE_LOGI("lobby: the master's check of this host: %s", kWords[static_cast<int>(now)]);
    return true;
}

// The word of a refusal that waiting cannot clear: every 4xx but 408, 409, 410 and 429 (a proof the master will not accept, a build
// below its floor, an identity it blocks, a route it does not have). The master's own error word, or the status as text when it gave
// none; empty for anything else, which may clear: those four, a 5xx and a network failure.
// MTA differs: it retries a timeout only (reference/mtasa-blue/Server/mods/deathmatch/utils/CMasterServerAnnouncer.h:154) and, after
// five tries five minutes apart, gives up until its 24 h reminder (:169-180). Ours never gives up on what may clear, because a host
// the master does not hold has no join code and is not in the browser; it also retries what the master's restart or this host's clock
// can clear (408, 409, 410).
std::string PermanentRefusal(const http::Response& resp) {
    if (!resp.ok || resp.status < 400 || resp.status >= 500) return {};
    if (resp.status == 408 || resp.status == 409 || resp.status == 410 || resp.status == 429) return {};
    const std::string why = ErrorWord(resp);
    return why.empty() ? std::to_string(resp.status) : why;
}

// POST /v1/leave for a session: the retraction of a lobby this process announced.
void SendLeave(const std::string& url, const std::string& sessionId, const std::string& token) {
    J::Json b;
    b["sessionId"] = sessionId;
    b["token"] = token;
    const http::Response resp = http::Post({"leave", true}, url, "/v1/leave", J::Dump(b), 5000);
    UE_LOGI("lobby: left lobby -> %s (%d)", resp.ok ? "ok" : "unreachable", resp.status);
}

}  // namespace

// The shape of a body: a hidden row's is the short one, except under the drill's control-fields defect, which sends the listed body for it.
bool ListedShape(bool listed) {
    return listed || coop::config::ResolveFlag(::coop::config_registry::rows::k2_red_hidden_sends);
}

int64_t SteadyNowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// With counts only: a nick and a description are not for the log.
void NoteCuts(const BodyCuts& cuts) {
    if (!cuts.any() || g_cutSaid.exchange(true)) return;
    UE_LOGW("lobby: a body past its %zu byte budget was cut -- description %s, %zu of %zu players dropped", kBodyBudget,
            cuts.descDropped ? "dropped" : "kept", cuts.playersDropped, cuts.playersTotal);
}

LobbyAnnouncer::~LobbyAnnouncer() { Stop(); }

std::string LogId(const std::string& lobbyId, bool listed) {
    return listed ? lobbyId : lobbyId.substr(0, 4) + "...";
}

HostInfo LobbyAnnouncer::Host(const std::string& masterUrl, const std::string& name,
                              const std::string& world,
                              bool locked, bool listed, int timeoutMs, int directPort, uint64_t sinceGen) {
    HostInfo info;
    // First, before the prior lobby is retired: a new listing on our servers while online services are off. Every
    // way to host and the deferred announce come through here.
    if (master_slots::ServicesOffFor(masterUrl)) {
        UE_LOGI("online: host not started: online services off");
        info.servicesOff = true;
        return info;
    }
    // The generation is read BEFORE our own Stop(), so a Stop() that finishes while that one is
    // still joining and leaving is counted (see `gen` below). One that moved since the caller decided to announce is a session
    // that ended in between: nothing is asked, so no lobby is made for it.
    const uint64_t entryGen = gen_.load();
    if (entryGen != sinceGen) {
        UE_LOGI("lobby: host announce -- the session ended before it began; nothing asked");
        return info;
    }
    // What this hosting already measured, for an announce made again within it: Stop() below drops it, as it does the code.
    RelayChoice relay;
    {
        std::lock_guard<std::mutex> lk(mu_);
        relay = request_.relay;
    }
    Stop();  // retire any prior lobby first (sends /leave, joins) -- on a worker, safe

    AnnounceRequest req{masterUrl, name, world, locked, timeoutMs, directPort};
    req.relay = std::move(relay);
    const BuildClaim claim = ReadBuildClaim();
    if (claim.present)
        UE_LOGI("lobby: announcing the build claim key=%u sha=%.8s", claim.key, claim.sha.c_str());
    // Stop() above left stop_ set (it ends the old heartbeat), so the flag cannot be read here: a
    // Stop() that begins from now on is told by the generation it moves, and the process shutdown
    // ends this create too. Our own Stop() adds exactly one to the generation, so entry + 1 is the
    // value of a session nobody has stopped since; any other value (a second Stop() before, during
    // or after ours, including one that completed inside the lead-in) is a bump we did not make and
    // cancels the create.
    const uint64_t gen = entryGen + 1;
    g_cutSaid.store(false);  // a new hosting says its first cut again
    reach_.store(Reach::Unknown, std::memory_order_release);  // a new hosting is told nothing yet
    info.gen = gen;
    const http::Response resp =
        CreateLobby(req, listed, claim, CreateStop{nullptr, &gen_, gen}, CurrentFacts(), false);
    // Kept whatever the create came to, so a retry of this hosting says the same numbers and measures nothing again.
    {
        std::lock_guard<std::mutex> tl(threadMu_);
        std::lock_guard<std::mutex> lk(mu_);
        if (gen_.load() == gen) request_.relay = req.relay;
    }
    // No master address in these lines: they reach the console, and which master was asked is the
    // caller's to name (master_slots::LogName).
    if (!resp.ok) { UE_LOGW("lobby: host announce -- master unreachable"); return info; }
    if (resp.status != 200) {
        UE_LOGW("lobby: host announce -- master returned %d (error word '%s')", resp.status, ErrorWord(resp).c_str());
        // Told as a refusal only when the master's answer is one waiting cannot clear (PermanentRefusal). A 408, 409, 410 or 429 (the
        // master's rate, or a NAT-shared lobby cap) and a 5xx may clear: they read as unreachable and are retried.
        if (const std::string word = PermanentRefusal(resp); !word.empty()) {
            info.refusedStatus = resp.status;
            info.refusedWord = word;
        }
        return info;
    }

    J::Json j;
    if (!J::ParseObject(resp.body, j)) { UE_LOGW("lobby: host announce -- malformed response"); return info; }
    info.sessionId      = J::Str(j, "sessionId");
    info.lobbyId        = J::Str(j, "lobbyId");
    info.token          = J::Str(j, "token");
    info.hostIdentity   = J::Str(j, "hostIdentity");
    info.signalingUrl   = J::Str(j, "signalingUrl");
    info.signalingToken = J::Str(j, "signalingToken");
    info.stun           = J::Str(j, "stun");
    info.turn           = J::ParseTurnCredential(j);
    // A DIRECT host is answered without the signaling block (the master's h_host: a direct host
    // never uses signaling), so only a P2P announce needs signalingUrl.
    info.ok = !info.sessionId.empty() && !info.token.empty() &&
              !info.hostIdentity.empty() && (directPort > 0 || !info.signalingUrl.empty());
    if (!info.ok) {
        UE_LOGW("lobby: host announce -- response missing session/token/identity%s",
                directPort > 0 ? "" : "/signaling");
        return info;
    }

    // Stash the creds + (re)start the heartbeat under threadMu_ so a concurrent Host
    // can never move-assign over a joinable hbThread_ (which would std::terminate).
    bool stored = false;
    {
        std::lock_guard<std::mutex> tl(threadMu_);
        // A Stop() bumps the generation before it takes threadMu_, so an unchanged generation here
        // means any later Stop() runs after the heartbeat below exists, and its /leave retracts this
        // lobby; a changed one means the session this lobby was made for has ended.
        if (gen_.load() == gen) {
            StopHeartbeatLocked();  // join anything that snuck in since the top Stop()
            {
                std::lock_guard<std::mutex> lk(mu_);
                request_   = req;
                // What the master said, kept for the next create (a restart of the master must not cost the code); an
                // answer with no code (an old master) leaves none held, and so does a cleartext master's, off this machine.
                const std::string code = J::Str(j, "code"), codeTag = J::Str(j, "codeTag");
                codeless_ = code.empty() || codeTag.empty();
                if (!code.empty() && !codeTag.empty() && CodesAllowedFor(masterUrl)) {
                    request_.heldCode = code;
                    request_.heldCodeTag = codeTag;
                }
                sessionId_ = info.sessionId;
                token_     = info.token;
                lobbyId_   = info.lobbyId;
                turnCur_   = info.turn.user;
                turnPrev_.clear();
                turnUri_   = info.turn.uri;
                listed_    = listed;
            }
            TakeReach(reach_, ReachOf(j));
            active_.store(true);
            StartHeartbeatLocked();
            // The master checks a row only from a started beat, and this lobby's session may be running already (a
            // lobby announced late): the first beat goes now and says so.
            RequestBeat();
            UE_LOGI("lobby: announced '%s' lobbyId=%s -- heartbeating", ue_wrap::log::Text(name).c_str(), LogId(info.lobbyId, listed).c_str());
            SayOwnRelay(req.relay, info.turn.uri);
            stored = true;
        }
    }
    if (stored) {
        // Told after threadMu_ is released, so no subscriber runs under a lock of this class.
        PublishHeld(true);
        return info;
    }
    // The POST runs outside threadMu_, like Stop()'s.
    UE_LOGI("lobby: host announce -- stopped while it was made; leaving lobbyId=%s", LogId(info.lobbyId, listed).c_str());
    SendLeave(masterUrl, info.sessionId, info.token);
    return HostInfo{};
}

std::string LobbyAnnouncer::OwnLobbyId() const {
    std::lock_guard<std::mutex> lk(mu_);
    return active_.load() ? lobbyId_ : std::string();
}

bool CodesAllowedFor(const std::string& masterUrl) {
    if (http::IsCleartextOffLoopback(masterUrl)) return false;
    return !(masterUrl.rfind("http://", 0) == 0 && coop::config::ResolveFlag(::coop::config_registry::rows::k2_insecure_local));
}

subscription::SubscriberList<const HeldCodeEvent&> heldCodeEvents{"lobby_announcer.heldCode"};

ReannounceResult LobbyAnnouncer::Reannounce() {
    ReannounceResult out;
    if (stop_.load() || coop::shutdown::IsShuttingDown()) { out.stopped = true; return out; }  // before any POST
    AnnounceRequest req;
    bool listed;
    bool first;
    {
        std::lock_guard<std::mutex> lk(mu_);
        req = request_;
        listed = listed_;
        first = sessionId_.empty();   // no lobby was ever made (KeepTrying): this create is a new contact, not the lobby's own
    }
    out.listed = listed;
    out.created = first;
    // The offline switch ends a new contact: a first create asks nothing of a master that services are off for. A lobby that exists
    // re-creates itself whatever the switch says, as its beat does.
    if (first && master_slots::ServicesOffFor(req.masterUrl)) {
        out.servicesOff = true;
        return out;
    }
    // The host may have changed its password since the lobby was first made: a create made again says the live value.
    if (const std::optional<bool> locked = LiveLocked()) req.locked = *locked;
    // Outside mu_: a POST never runs under it. The claim is read again, so the re-announced lobby
    // carries the same one.
    const http::Response resp =
        CreateLobby(req, listed, ReadBuildClaim(), CreateStop{&stop_, nullptr, 0}, CurrentFacts(), !first);
    {
        std::lock_guard<std::mutex> lk(mu_);
        request_.relay = req.relay;
    }
    out.reached = resp.ok;
    out.status = resp.status;
    out.refused = PermanentRefusal(resp);
    if (!resp.ok || resp.status != 200) return out;
    J::Json j;
    if (!J::ParseObject(resp.body, j)) return out;
    std::string sessionId = J::Str(j, "sessionId");
    std::string lobbyId = J::Str(j, "lobbyId");
    std::string token = J::Str(j, "token");
    if (sessionId.empty() || token.empty() || lobbyId.empty()) return out;
    // The TURN, signaling and STUN fields of the answer are not taken (the address is read for the log alone): the host's
    // session keeps its credential, and the master's next beat answer re-sends the renewal (QueueTurnRenewal accepts
    // it because the session still holds the old one). The swap happens even when stop_ was set during
    // the POST: Stop() joins this thread before it copies the session fields, so its /leave
    // retracts this new lobby.
    const std::string turnUri = J::ParseTurnCredential(j).uri;
    SayOwnRelay(req.relay, turnUri);
    {
        std::lock_guard<std::mutex> lk(mu_);
        turnUri_ = turnUri;
        sessionId_ = std::move(sessionId);
        token_ = std::move(token);
        lobbyId_ = lobbyId;
        // A lobby made here for the first time is held from now on (Stop() reads the id, so its /leave retracts this one too).
        active_.store(true);
        // The code the master now holds for this host: the one carried back, or a fresh one when it could not keep it.
        // A cleartext master off this machine holds no code of ours: the answer's is ignored.
        const bool keep = CodesAllowedFor(request_.masterUrl);
        request_.heldCode = keep ? J::Str(j, "code") : std::string();
        request_.heldCodeTag = keep ? J::Str(j, "codeTag") : std::string();
        codeless_ = J::Str(j, "code").empty() || J::Str(j, "codeTag").empty();
    }
    TakeReach(reach_, ReachOf(j));
    failing_.store(false, std::memory_order_release);
    PublishHeld(true, /*reachOnly=*/false, /*created=*/first);
    out.ok = true;
    out.lobbyId = std::move(lobbyId);
    return out;
}

void LobbyAnnouncer::HeartbeatLoop() {
    // The master stamped last_seen at /v1/host, so the first beat is one interval out.
    // 30 s: three beats to the master's 90 s lobby expiry, so one lost beat does not delist.
    // Sleep in 0.5s slices so Stop()/shutdown is responsive; bail on global shutdown so
    // we never issue HTTP into a tearing-down process.
    bool forgotten = false;  // the master answered a beat that it holds no such session
    int retryS = 0;          // seconds the next re-announce waits after a failure; 0: at once
    int waitS = 30;          // seconds before the next beat or re-announce
    std::string lastFields;  // the field names of the last beat, said again only when they change
    BeatGap gap;             // the bound on asked beats
    while (!stop_.load() && !coop::shutdown::IsShuttingDown()) {
        // An asked beat (RequestBeat) ends the wait when BeatGap allows it and is kept until then; a re-create is never held.
        for (int i = 0; i < waitS * 2 && !stop_.load() && !coop::shutdown::IsShuttingDown() &&
                        !(beatNow_.load() && (recreate_.load() || gap.Ready(std::chrono::steady_clock::now()))); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        if (stop_.load() || coop::shutdown::IsShuttingDown()) break;
        const bool requested = beatNow_.exchange(false);
        if (requested) gap.Took(std::chrono::steady_clock::now());
        // A renew whose answer was lost dropped the held pair: the lobby is created again now, and the master names the code
        // it holds for this host.
        if (recreate_.exchange(false)) { forgotten = true; retryS = 0; }

        if (forgotten) {
            const ReannounceResult r = Reannounce();
            if (r.stopped) break;
            if (r.servicesOff) {
                // Master server and relay went off for a lobby that was never made: no new contact starts. The failure stays kept,
                // so the host's Retry, or the switch coming on again, starts this thread again.
                UE_LOGI("lobby: announcing stopped -- Master server and relay is off");
                break;
            }
            // A failure that may clear is told only while no code is held (a first create, or a lost renew's re-create): with a
            // code held the lobby is still the host's and the code is what it carries back, so nothing is said until it is made. A
            // master that gives no code (an old one) has none to lose: its lobby's state stays Unsupported. A refusal is told
            // always, below.
            const auto heldNothing = [this] {
                std::lock_guard<std::mutex> lk(mu_);
                return request_.heldCode.empty() && !codeless_;
            };
            if (!r.refused.empty()) {
                // The game goes on, unlisted. A host that wants the listing back presses Retry (RetryNow), which starts this thread
                // again, or hosts again.
                UE_LOGW("lobby: the master refused announcing again (%s) and waiting cannot change "
                        "that -- no more tries until the host asks", r.refused.c_str());
                // The master no longer holds this lobby, so a code held for it is dead: dropped, and the refusal is told whatever
                // it was.
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    request_.heldCode.clear(); request_.heldCodeTag.clear();
                }
                failing_.store(true, std::memory_order_release);
                // The thread is over from here: cleared before the event, so the Retry that follows the event starts a new one.
                loopRunning_.store(false, std::memory_order_release);
                PublishFailure(HeldFailure::Refused, r.refused);
                break;
            }
            retryS = (retryS == 0) ? 30 : std::min(retryS * 2, 300);
            if (r.ok) {
                forgotten = false;
                UE_LOGI("lobby: announced again lobbyId=%s listed=%d", LogId(r.lobbyId, r.listed).c_str(),
                        r.listed ? 1 : 0);
                // The next beat goes at once: it carries `listed`, so a master that ignored it on
                // /v1/host hides the lobby within that beat, and it confirms the new lobby.
                waitS = 0;
            } else {
                const std::string why = !r.reached ? "unreachable"
                                        : r.status != 200 ? "status=" + std::to_string(r.status)
                                                          : "a malformed answer";
                UE_LOGW("lobby: announcing again failed (%s) -- next try in %d s", why.c_str(), retryS);
                waitS = retryS;
                failing_.store(true, std::memory_order_release);
                if (heldNothing() && !stop_.load()) PublishFailure(HeldFailure::Unreachable, std::string());
            }
            continue;
        }

        // The credential the host's session holds is reported while it is one of this lobby's, so the
        // master can renew it or re-send the renewal the host missed; a session holding another is not
        // this lobby's (a late beat of a retired lobby) and asks for nothing.
        const std::string held = AppliedTurnUser();
        std::string url, sid, tok, heldLobby;
        bool listed, ours;
        {
            std::lock_guard<std::mutex> lk(mu_);
            url = request_.masterUrl; sid = sessionId_; tok = token_; heldLobby = lobbyId_;
            listed = listed_;
            ours = !held.empty() && (held == turnCur_ || held == turnPrev_);
        }
        int (*const countFn)() = playerCountFn_.load(std::memory_order_acquire);
        const int pc = countFn ? countFn() : 1;
        // The reads only the game thread may make are asked for now and answered before the next beat: this beat sends
        // the last answer, so the day can lag one beat.
        if (void (*const prepare)() = prepareFn_.load(std::memory_order_acquire)) prepare();
        const LobbyFacts facts = CurrentFacts();

        J::Json b;
        b["sessionId"] = sid;
        b["token"] = tok;
        b["players_cur"] = pc;
        b["players_max"] = player_limit::Max();  // the host's row, so a change reaches the browser
        b["listed"] = listed;
        AddLocked(b, LiveLocked());  // the host may change its password while the lobby lives
        const bool shape = ListedShape(listed);
        if (LobbyLinks (*const linksFn)() = linksFn_.load(std::memory_order_acquire); linksFn && shape) {
            const LobbyLinks l = linksFn();
            b["links"] = J::Json{{"relayed", l.relayed}, {"direct", l.direct}, {"lan", l.lan}};
        }
        if (ours) b["turn_user"] = held;
        BodyCuts cuts;
        const std::string beatBody = DumpWithFacts(b, facts, shape, SteadyNowMs(), cuts);
        NoteCuts(cuts);
        NoteFields("beat", url, beatBody, &lastFields);
        const http::Response resp = http::Post({"heartbeat", true}, url, "/v1/heartbeat", beatBody, 8000);
        // The master's own answer to a session it does not hold (h_heartbeat, server/src/lobby.rs)
        // is "unknown session or bad token"; the match is on "unknown session", and the local fake
        // master (fake_master.py) answers the same words. A 403 from anything else, a proxy, is a
        // plain failure and mints no duplicate lobby. MTA re-announces on a timer: after a timeout
        // it retries 5 times, 5 minutes apart, and otherwise gives up to a 24 h reminder (:48-49,
        // :154-181 and :232 of reference/mtasa-blue/Server/mods/deathmatch/utils/
        // CMasterServerAnnouncer.h), and its push re-sends the same entry every 10 minutes (:50,
        // :96-109), an upsert on address. A proved create is an upsert on the host's key (it
        // replaces that key's row and keeps its lobbyId, server/src/lobby/host.rs); a lobby the
        // master forgot has no row to replace, so the re-announce mints a new one. We retry on the
        // 30/60/120/240/300 s schedule until the master answers, because a lobby the master forgot
        // is missing from the browser.
        if (IsUnknownSession(resp)) {
            UE_LOGW("lobby: the master no longer knows lobbyId=%s (403) -- announcing again",
                    LogId(heldLobby, listed).c_str());
            forgotten = true;
            waitS = retryS;
            continue;
        }
        if (!resp.ok || resp.status != 200) {
            UE_LOGW("lobby: heartbeat -> %s (status=%d) -- lobby may expire if this persists",
                    resp.ok ? "non-200" : "unreachable", resp.status);
            waitS = 30;
            continue;
        }
        retryS = 0;
        waitS = 30;
        // What the beat carried: a hidden row's carries no day, mode, custom or cheats.
        const int sentDay = listed ? facts.day : 0;
        UE_LOGI("announce: beat sent day=%d", sentDay);
        {
            std::lock_guard<std::mutex> lk(mu_);
            answered_ = AnsweredBeat{answered_.count + 1, sentDay, listed ? facts.mode : -1, listed && facts.custom, listed && facts.cheats};
        }
        if (requested) requestedBeats_.fetch_add(1, std::memory_order_release);
        // The reach word rides every answer, the TURN-only ones too, so it is read before the early end below.
        J::Json j;
        const bool parsed = J::ParseObject(resp.body, j);
        // A change of the word is told to the list, with the code as held: the notice of a closed port rides on it.
        if (parsed && TakeReach(reach_, ReachOf(j))) PublishHeld(true, /*reachOnly=*/true);
        // A renewal in the answer goes to the net thread, which writes it where no accept runs.
        if (!ours || stop_.load() || !parsed) continue;
        const TurnCredential fresh = J::ParseTurnCredential(j);
        if (fresh.user.empty()) continue;
        // Only a queued renewal becomes one of this lobby's: rotating on a refused one would leave the
        // session's own credential in neither slot, and the host would never report it again.
        if (!QueueTurnRenewal(held, fresh)) continue;
        RelayChoice moved;   // filled when the renewal is for another address than the last
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (fresh.user != turnCur_) {
                turnPrev_ = turnCur_;
                turnCur_ = fresh.user;
            }
            if (fresh.uri != turnUri_) {
                turnUri_ = fresh.uri;
                moved = request_.relay;
            }
        }
        SayOwnRelay(moved, fresh.uri);
    }
}

LobbyFacts LobbyAnnouncer::CurrentFacts() const {
    LobbyFacts (*const fn)() = factsFn_.load(std::memory_order_acquire);
    return fn ? fn() : LobbyFacts{};
}

std::optional<bool> LobbyAnnouncer::LiveLocked() const {
    std::optional<bool> (*const fn)() = lockedFn_.load(std::memory_order_acquire);
    return fn ? fn() : std::nullopt;
}

AnsweredBeat LobbyAnnouncer::LastAnsweredBeat() const {
    std::lock_guard<std::mutex> lk(mu_);
    return answered_;
}

void LobbyAnnouncer::RequestBeat() {
    if (active_.load()) beatNow_.store(true);
}

void LobbyAnnouncer::SetListed(bool listed) {
    std::string url, pub, tok;
    {
        std::lock_guard<std::mutex> lk(mu_);
        // No lobby yet, and the retry loop holds the request: the lobby it makes will have the visibility the host has now.
        if (!active_.load() || lobbyId_.empty()) {
            if (failing_.load(std::memory_order_acquire)) listed_ = listed;
            return;
        }
        listed_ = listed;
        url = request_.masterUrl; pub = lobbyId_; tok = token_;
    }
    // Fire-and-forget on a detached worker (don't block the UI thread on a round-trip).
    J::Json b;
    b["lobbyId"] = pub;
    b["token"] = tok;
    b["listed"] = listed;
    const std::string body = J::Dump(b);
    std::thread([url, body, listed] {
        if (coop::shutdown::IsShuttingDown()) return;
        try {
            const http::Response resp = http::Post({"visibility", true}, url, "/v1/visibility", body, 8000);
            UE_LOGI("lobby: visibility listed=%d -> %s (%d)", listed ? 1 : 0, resp.ok ? "ok" : "unreachable", resp.status);
        } catch (...) { UE_LOGW("lobby: visibility listed=%d stopped on an exception; the next beat carries it", listed ? 1 : 0); }
    }).detach();
    // A row shown is checked without waiting for the 30 s beat: the beat carries `listed` and the master brings the row's
    // next check forward for a listed one. A row hidden asks for a beat too: that one carries no names and no
    // description, and the master empties what it held of both.
    RequestBeat();
}

void LobbyAnnouncer::StopHeartbeatLocked() {
    // Caller holds threadMu_. Signals + joins the heartbeat thread. Does NOT send
    // /leave (Stop()'s job). Safe when no thread is running (joinable() is false).
    stop_.store(true);
    if (hbThread_.joinable()) hbThread_.join();
}

void LobbyAnnouncer::Stop() {
    // First, before anything can block: a Host() in flight on another thread reads this to know the
    // session it announces for has ended (its own leading Stop() adds one, which it counts for;
    // any further bump cancels it).
    gen_.fetch_add(1);
    std::string url, sid, tok;
    {
        std::lock_guard<std::mutex> tl(threadMu_);
        active_.store(false);
        StopHeartbeatLocked();
        // After the join: the thread being joined may set it as it ends, and a retry of a session that is over must find it false.
        failing_.store(false, std::memory_order_release);
        // Copy + clear the creds INSIDE threadMu_: Host() writes them under threadMu_
        // too, so a concurrent Host() re-host is fully serialized against this Stop() --
        // its fresh sessionId can never be consumed by THIS call's /leave below. The heartbeat
        // thread's Reannounce() has already ended at the join above.
        std::lock_guard<std::mutex> lk(mu_);
        // The retry loop may have made the lobby while the join above waited for it: it is retracted below, and not held.
        active_.store(false);
        url = request_.masterUrl; sid = sessionId_; tok = token_;
        sessionId_.clear(); token_.clear(); lobbyId_.clear(); turnCur_.clear(); turnPrev_.clear(); turnUri_.clear();
        request_.heldCode.clear(); request_.heldCodeTag.clear();   // a code never outlives its lobby
        request_.relay = RelayChoice{};                            // nor the relay numbers their hosting
    }
    // No session id: no lobby was made (or none is left), so there is no /leave to send.
    if (!url.empty() && !sid.empty()) SendLeave(url, sid, tok);
}

}  // namespace coop::net::lobby
