// coop/net/announce_body.cpp -- see announce_body.h.

#include "announce_body.h"

#include "coop/net/lobby_announcer.h"
#include "ue_wrap/core/log.h"

#include <algorithm>

namespace coop::net::lobby {

namespace J = coop::net::jsonu;

void AddLocked(J::Json& body, std::optional<bool> locked) {
    if (locked) body["locked"] = *locked;
}

bool RunAnnounceBodySelftest() {
    int pass = 0, total = 0;
    auto check = [&](bool ok, const char* what) {
        ++total;
        if (ok) { ++pass; return; }
        UE_LOGE("announce_body selftest FAIL: %s", what);
    };

    const LobbyFacts facts;
    BodyCuts cuts;
    for (const bool listed : {true, false}) {
        const auto built = [&](std::optional<bool> locked) {
            J::Json body;
            AddLocked(body, locked);
            return DumpWithFacts(body, facts, listed, 0, cuts);
        };
        check(built(std::nullopt).find("\"locked\"") == std::string::npos, "a beat with no value carries `locked`");
        check(built(true).find("\"locked\":true") != std::string::npos, "a locked host's beat does not say so");
        check(built(false).find("\"locked\":false") != std::string::npos, "an open host's beat does not say so");
    }

    if (pass == total) {
        UE_LOGI("announce_body selftest: ALL PASS (%d checks)", total);
        return true;
    }
    UE_LOGE("announce_body selftest: %d/%d checks passed", pass, total);
    return false;
}

std::string DumpWithFacts(J::Json& body, const LobbyFacts& facts, bool listed, int64_t nowMs, BodyCuts& cuts) {
    cuts = BodyCuts{};
    // A row that is not listed carries only what a code join needs: no names, no description, no facts but `started`. A hidden game
    // tells the master its address, its game's name and version and how many play, and never who plays in it. `names` false and an
    // empty description make the master empty both it held from a listed beat (a Hide after a Show). `started` is the master's
    // clock for its reachability check, so a hidden row says it as a listed one does.
    if (!listed) {
        body["started"] = facts.started;
        body["names"] = false;
        body["desc"] = "";
        return J::Dump(body);
    }
    if (facts.day > 0) body["day"] = facts.day;
    if (facts.mode >= 0) body["mode"] = facts.mode;
    body["names"] = facts.namesOn;
    body["custom"] = facts.custom;   // always said: false is an answer, and the row's key says the host spoke
    body["cheats"] = facts.cheats;   // always said, for the same reason
    body["started"] = facts.started; // always said: a build that omits it is counted started at its first beat
    J::Json players = J::Json::array();
    if (facts.namesOn) {
        for (const LobbyPlayer& p : facts.players) {
            // A host with no name yet is still sent: the master drops a nameless entry itself, and the row it kept
            // is the host's own the moment the name lands. A guest with no name has nothing to list.
            if (p.nick.empty() && !p.host) continue;
            J::Json e;
            e["n"] = p.nick;
            e["s"] = std::max<int64_t>(0, (nowMs - p.joinedMs) / 1000);
            if (p.host) e["h"] = 1;
            players.push_back(std::move(e));
        }
    }
    cuts.playersTotal = players.size();
    body["players"] = players;
    body["desc"] = facts.desc;
    std::string out = J::Dump(body);
    if (out.size() > kBodyBudget) {
        body.erase("desc");
        cuts.descDropped = true;
        out = J::Dump(body);
    }
    while (out.size() > kBodyBudget && !players.empty()) {
        players.erase(players.size() - 1);
        ++cuts.playersDropped;
        body["players"] = players;
        out = J::Dump(body);
    }
    return out;
}

}  // namespace coop::net::lobby
