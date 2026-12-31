// coop/net/lobby_create.cpp -- see lobby_create.h.

#include "lobby_create.h"

#include "coop/game_build/game_build.h"
#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/build_number.h"
#include "coop/net/lobby_announcer.h"  // what this file defines of the drill's readers
#include "coop/net/lobby_proof.h"
#include "coop/net/master_slots.h"  // OriginOf: which switch governs a contact this master asks for
#include "coop/net/online_services.h"
#include "coop/net/peer_identity.h"  // LocalIdentityString -- the identity joiners dial
#include "coop/net/player_limit.h"  // Max -- the lobby's players_max
#include "coop/session/shutdown.h"
#include "coop/version.h"  // kGameTarget -- the announced identity pair's game half
#include "json_util.h"  // internal, co-located in src/coop/net/ (not a public API header)
#include "ue_wrap/core/log.h"

#include <mutex>

namespace coop::net::lobby {
namespace {

namespace J = coop::net::jsonu;

using coop::build_trust::BuildClaim;

// How many requests carried a join code or its tag to a cleartext master off this machine (CodeFieldsSentToCleartext).
std::atomic<uint32_t> g_codeToCleartext{0};

// The field names of the last create ("host") and the last beat ("beat") this process sent, as NoteFields saw them; a name only, so
// a drill reads what a body carried without a value reaching a log or a record.
std::mutex g_fieldsMu;
std::string g_fieldsHost;
std::string g_fieldsBeat;

// The POST /v1/host body of a request: the first announce and every re-announce build it here, so
// a re-announced lobby carries the same identity, claim, facts and (current) listing as the first, within
// the byte budget. `nonce` and `proof` ride along when the create is proved (both empty: the old master's create).
std::string HostBody(const AnnounceRequest& r, bool listed, const BuildClaim& claim,
                     const std::string& nonce, const std::string& proof, const LobbyFacts& facts) {
    // nlohmann builds + escapes the body (name/world are user-supplied -> may contain
    // quotes/backslashes; never string-concat them into JSON). J::Dump uses the
    // replace error handler so invalid-UTF-8 input can't throw out of a worker.
    J::Json b;
    b["name"] = r.name;
    // The Paper-pair identity: the game target plus the build number (proto). There is no "version"
    // field -- the mod-semver axis was retired whole (RULE 2).
    b["game"] = coop::version::kGameTarget;      // join gate tier 1
    b["game_build"] = coop::game_build::Running().id.key;  // the game this host runs, for the browser's mark
    b["proto"] = static_cast<int>(coop::net::kProtocolVersion);  // the build number (tier 2)
    // The world's name is a listing's: a hidden row's join needs the address and the game, and no list shows it.
    if (ListedShape(listed)) b["world"] = r.world;
    // The identity joiners dial. It is this install's durable PUBLIC KEY rendered `gen:<64 hex>` --
    // the same value the admission challenge proves possession of, so the rendezvous name and the
    // provable name are one thing (RULE 2). It is REQUIRED: the master mints no per-session name to
    // stand in for a host that sends none, and `/v1/host` answers a missing or malformed identity
    // with a named 400. There is no fallback, because a minted name is one the master asserts on
    // our behalf, and the relay registers only names their holder signed for.
    b["identity"] = coop::net::peer_identity::LocalIdentityString();
    b["locked"] = r.locked;
    b["players_max"] = player_limit::Max();
    if (r.directPort > 0) {  // DIRECT lobby (see header): master advertises src-ip:port
        b["conn"] = "direct";
        b["direct_port"] = r.directPort;
    }
    if (claim.present) {
        b["build_sha"] = claim.sha;
        b["build_key"] = claim.key;
        b["build_sig"] = claim.sig;
    }
    b["listed"] = listed;
    if (r.directPort <= 0) {  // this hosting's measure of the master's relays, for its pick
        J::Json ms = J::Json::object();
        for (const auto& [id, n] : r.relay.ms) ms[id] = n;
        if (!ms.empty()) b["relay_ms"] = ms;
        if (!r.relay.wish.empty()) b["relay_wish"] = r.relay.wish;
    }
    if (!r.heldCode.empty() && !r.heldCodeTag.empty()) {
        b["code"] = r.heldCode;
        b["codeTag"] = r.heldCodeTag;
    }
    // The drill's control-insecure defect: a pair in the create for a cleartext master, which no real announce sends (two fixed words, not a code the
    // master gave).
    if (!CodesAllowedFor(r.masterUrl) && coop::config::ResolveFlag(::coop::config_registry::rows::k2_red_insecure_sends)) {
        b["code"] = "K2REDARM";
        b["codeTag"] = "k2redarm";
    }
    if (!proof.empty()) {
        b["nonce"] = nonce;
        b["proof"] = proof;
    }
    BodyCuts cuts;
    std::string out = DumpWithFacts(b, facts, ListedShape(listed), SteadyNowMs(), cuts);
    NoteCuts(cuts);
    NoteFields("host", r.masterUrl, out, nullptr);
    return out;
}

// What the challenge came to: a nonce to sign, a master that has no such route (an old master),
// or a failure to hand back as the create's own.
enum class Challenge { Nonce, OldMaster, Failed };

bool Is64LowerHex(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s)
        if (!(('0' <= c && c <= '9') || ('a' <= c && c <= 'f'))) return false;
    return true;
}

// The relays a challenge's answer lists, as the master sent them.
std::vector<relay_ping::Relay> ReadRelays(const J::Json& answer) {
    std::vector<relay_ping::Relay> out;
    const auto list = answer.find("relays");
    if (list == answer.end() || !list->is_array()) return out;
    for (const J::Json& entry : *list)
        // An id is cut one byte past its limit, so a longer one is dropped instead of becoming another relay's.
        if (entry.is_object())
            out.push_back({J::StrN(entry, "id", relay_ping::kMaxIdLen + 1), J::StrN(entry, "addr", 256)});
    return out;
}

// The hosting's one measure of the master's relays, after the first challenge it answered. Only a brokered lobby has a
// relay, and one relay is no choice. False when a stop ended the measure: nothing is kept then.
bool MeasureRelays(AnnounceRequest& r, const std::vector<relay_ping::Relay>& sent, const CreateStop& stop) {
    if (r.directPort > 0 || r.relay.asked) return true;
    RelayChoice choice;
    choice.asked = true;
    choice.relays = relay_ping::Accept(sent);
    if (choice.relays.size() >= 2 &&
        online_services::MayContact(master_slots::OriginOf(r.masterUrl), {"relay ping"})) {
        if (const std::string wish = coop::config::ResolveEnum(::coop::config_registry::rows::net_relay); wish != "auto")
            choice.wish = wish;
        const relay_ping::Result measured = relay_ping::Measure(
            choice.relays, http::IsLoopbackLiteral(http::HostName(r.masterUrl)), [&stop] { return stop.Now(); });
        if (measured.stopped) return false;
        std::string said;
        for (size_t i = 0; i < choice.relays.size(); ++i) {
            const std::optional<int> ms = measured.ms[i];
            if (ms) choice.ms.emplace_back(choice.relays[i].id, *ms);
            said += choice.relays[i].id + "=" + (ms ? std::to_string(*ms) : std::string("-")) + " ";
        }
        UE_LOGI("lobby: relays %swish=%s (%d ms)", said.c_str(), choice.wish.empty() ? "auto" : choice.wish.c_str(),
                measured.tookMs);
    }
    r.relay = std::move(choice);
    return true;
}

// POST /v1/host/challenge, whose answer is the nonce one create signs. `failure` is the response to
// return as the create's when this is Failed (unreachable, another status, another 404). A 200
// whose nonce is not 64 hex is a master that does not speak this exchange: the old-master case.
Challenge FetchChallenge(const AnnounceRequest& r, bool sessionOwned, std::string& nonce,
                         std::vector<relay_ping::Relay>& relays, http::Response& failure) {
    const http::Response resp =
        http::Post({"host challenge", sessionOwned}, r.masterUrl, "/v1/host/challenge", "{}", r.timeoutMs);
    if (resp.ok && J::IsOldMasterNotFound(resp)) return Challenge::OldMaster;
    if (!resp.ok || resp.status != 200) { failure = resp; return Challenge::Failed; }
    J::Json j;
    if (!J::ParseObject(resp.body, j) || !Is64LowerHex(J::Str(j, "nonce"))) return Challenge::OldMaster;
    nonce = J::Str(j, "nonce");
    relays = ReadRelays(j);
    return Challenge::Nonce;
}

}  // namespace

// The master's own error word of a refusal ("proof-required"), empty when the body has none. A word reaches the page and the hint, so it
// is cut to the length of the words a master speaks (32, as the join by code reads them) and drawn as any master text is.
std::string ErrorWord(const http::Response& resp) {
    J::Json j;
    return J::ParseObject(resp.body, j) ? J::ShownText(J::StrN(j, "error", 32)) : std::string();
}

// The field NAMES of a request body (never a value), as one log line, and the count of those that carried a code to a master that must
// not have one. This is what a hidden row's "no names, no description" and an insecure master's "no code" are read from, in the log and
// by the drill. `lastFields` (a beat's own, kept by the caller) says a repeated set once, so a beat every 30 s is not a line every 30 s.
void NoteFields(const char* route, const std::string& masterUrl, const std::string& body, std::string* lastFields) {
    J::Json j;
    if (!J::ParseObject(body, j)) return;
    std::string names, said;   // `said` is what the record keeps: an empty description says nothing, and is not a name in it
    bool code = false;
    for (auto it = j.begin(); it != j.end(); ++it) {
        if (it.key() == "code" || it.key() == "codeTag") code = true;
        if (!names.empty()) names += ",";
        names += it.key();
        if (it.key() == "desc" && it.value().is_string() && it.value().get<std::string>().empty()) continue;
        if (!said.empty()) said += ",";
        said += it.key();
    }
    {
        std::lock_guard<std::mutex> lk(g_fieldsMu);
        if (std::string(route) == "host") g_fieldsHost = said;
        else if (std::string(route) == "beat") g_fieldsBeat = said;
    }
    if (code && !CodesAllowedFor(masterUrl)) {
        g_codeToCleartext.fetch_add(1, std::memory_order_relaxed);
        UE_LOGE("lobby: a %s request carried a join code to a cleartext master off this machine", route);
    }
    if (names.empty()) return;   // the challenge's "{}": nothing to name
    if (lastFields) {
        if (*lastFields == names) return;
        *lastFields = names;
    }
    UE_LOGI("lobby: sent %s fields: %s", route, names.c_str());
}

uint32_t CodeFieldsSentToCleartext() { return g_codeToCleartext.load(std::memory_order_relaxed); }

std::string SentFieldNames(const std::string& route) {
    std::lock_guard<std::mutex> lk(g_fieldsMu);
    return route == "host" ? g_fieldsHost : route == "beat" ? g_fieldsBeat : std::string();
}

void ClearSentFields(const std::string& route) {
    std::lock_guard<std::mutex> lk(g_fieldsMu);
    (route == "host" ? g_fieldsHost : g_fieldsBeat).clear();
}

void SayOwnRelay(const RelayChoice& choice, const std::string& turnUri) {
    if (choice.relays.size() < 2 || turnUri.empty()) return;
    std::string id = "?";
    for (const relay_ping::Relay& relay : choice.relays) {
        if (turnUri != "turn:" + relay.address) continue;
        id = relay.id;
        break;
    }
    UE_LOGI("lobby: this game's relay is %s", id.c_str());
}

bool CreateStop::Now() const {
    return coop::shutdown::IsShuttingDown() || (flag != nullptr && flag->load()) ||
           (gen != nullptr && gen->load() != genAtStart);
}

// One create, proved. The first announce and every re-announce come through here, so both sign the
// same way. A create is a challenge then a POST that carries the signed nonce; the signature is
// made fresh on every try, since a nonce is single-use. A refused nonce (410) or a missing proof
// (409) is retried ONCE with a new challenge, so a create takes at most four POSTs (two
// challenges, two creates); a bad proof (400) is a bug or a misconfigured master and is not
// retried. A master with no challenge route is an old master and gets the create it understands,
// unproved: a P2P host's signaling and TURN come only from that answer, so an unlisted host would
// fall back to a direct listen.
//
// `stop` is read before every POST after the first, so a slow master cannot hold a stopping caller
// for the sum of four requests. An abandoned create returns a response that is not ok.
//
// `sessionOwned` is true only for the heartbeat's re-announce: the running lobby relisting itself,
// which the offline switch does not end. A first announce is a new contact and passes false.
http::Response CreateLobby(AnnounceRequest& r, bool listed, const BuildClaim& claim,
                           const CreateStop& stop, const LobbyFacts& facts, bool sessionOwned) {
    auto stopped = [&stop] {
        const bool now = stop.Now();
        if (now) UE_LOGI("lobby: host announce -- stopped before the next request");
        return now;
    };
    // MTA sends one request per announce and retries only a timeout (CMasterServerAnnouncer.h:154);
    // here a create is a challenge and a POST, and a spent or missing nonce is retried once.
    http::Response resp;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (attempt > 0 && stopped()) return http::Response{};
        std::string nonce;
        std::vector<relay_ping::Relay> relays;
        http::Response failure;
        const Challenge ch = FetchChallenge(r, sessionOwned, nonce, relays, failure);
        if (ch == Challenge::Failed) return failure;
        if (stopped()) return http::Response{};
        // The create says the numbers, so they are measured before it; a stop meanwhile abandons it.
        const bool measured = MeasureRelays(r, relays, stop);
        if (stopped() || !measured) return http::Response{};
        if (ch == Challenge::OldMaster) {
            // RETIREMENT: this branch goes when every master in the compiled-in list answers the
            // challenge route (the lobby-proof design, "Retirement"); the build that drops it says so
            // in its release notes.
            static std::atomic<bool> said{false};
            if (!said.exchange(true))
                UE_LOGW("lobby: this master predates the lobby proof -- announcing unproved");
            return http::Post({"host", sessionOwned}, r.masterUrl, "/v1/host",
                              HostBody(r, listed, claim, {}, {}, facts), r.timeoutMs);
        }
        // The name signed is the host part of the URL that was dialled, taken by the same code that
        // dials it, so a proof made for a master that was not asked verifies nowhere else.
        const std::string proof = coop::net::lobby_proof::ProofHex(
            coop::net::peer_identity::LocalIdentityString(), nonce, http::HostName(r.masterUrl));
        if (proof.empty()) {
            UE_LOGW("lobby: host announce -- no proof could be made");
            return http::Response{};
        }
        resp = http::Post({"host", sessionOwned}, r.masterUrl, "/v1/host",
                          HostBody(r, listed, claim, nonce, proof, facts), r.timeoutMs);
        if (!resp.ok) return resp;
        const std::string why = ErrorWord(resp);
        if (resp.status == 400 && why == "bad-proof") {
            UE_LOGW("lobby: host announce -- the master refused the proof (bad-proof)");
            return resp;
        }
        if (resp.status == 403) {
            if (why == "build-too-old")
                UE_LOGW("lobby: host announce -- the master refuses this build -- update Multivoid");
            else if (why == "blocked")
                UE_LOGW("lobby: host announce -- the master has blocked this install's identity");
            else
                UE_LOGW("lobby: host announce -- the master refused it (403)");
            return resp;
        }
        const bool retryable = (resp.status == 410 && why == "nonce-expired") ||
                               (resp.status == 409 && why == "proof-required");
        if (!retryable) return resp;
        if (attempt == 1 && resp.status == 409)
            UE_LOGW("lobby: host announce -- the master requires a signed announce and refused this one");
    }
    return resp;
}

}  // namespace coop::net::lobby
