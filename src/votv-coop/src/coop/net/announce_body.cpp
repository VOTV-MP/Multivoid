// coop/net/announce_body.cpp -- see announce_body.h.

#include "announce_body.h"

#include <algorithm>

namespace coop::net::lobby {

namespace J = coop::net::jsonu;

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
