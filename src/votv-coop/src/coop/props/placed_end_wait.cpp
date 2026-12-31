#include "coop/props/placed_end_wait.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/protocol.h"

#include "ue_wrap/core/hot_path_guard.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <unordered_map>

namespace coop::props::placed_end_wait {
namespace {

struct Waiting {
    int ends = 0;   // sent and not answered
    std::vector<coop::net::PropSpawnPayload> spawns;
};
std::unordered_map<std::string, Waiting> g_waiting;
uint32_t g_met = 0;   // dev::Met

std::string KeyOf(const coop::net::WireKey& key) {
    return std::string(key.data, std::min<size_t>(key.len, sizeof(key.data)));
}

}  // namespace

void NoteKeyOnlyEnd(const coop::net::WireKey& key) {
    UE_ASSERT_GAME_THREAD("placed_end_wait::NoteKeyOnlyEnd");
    if (key.len) ++g_waiting[KeyOf(key)].ends;
}

bool Hold(const coop::net::PropSpawnPayload& spawn) {
    if (g_waiting.empty()) return false;
    const auto it = g_waiting.find(KeyOf(spawn.key));
    if (it == g_waiting.end()) return false;
    ++g_met;
    // [dev] the placed_end drill's red arm (never set): the spawn is not kept, and binds by its key.
    static const bool s_red = coop::config::ResolveEnum(coop::config_registry::rows::placed_end_red) == "key";
    if (s_red) {
        UE_LOGW("placed_end_wait: DRILL -- the spawn of eid=%u under key '%s' is not kept (dev.placed_end_red)",
                spawn.elementId, it->first.c_str());
        return false;
    }
    it->second.spawns.push_back(spawn);
    UE_LOGI("placed_end_wait: the spawn of eid=%u under key '%s' waits for the host's answer to this client's end of the key",
            spawn.elementId, it->first.c_str());
    return true;
}

std::vector<coop::net::PropSpawnPayload> TakeAnswered(const coop::net::PropDestroyPayload& answer) {
    const auto it = g_waiting.find(KeyOf(answer.key));
    if (it == g_waiting.end()) return {};
    Waiting& w = it->second;
    const size_t before = w.spawns.size();
    if (answer.elementId != 0)
        w.spawns.erase(std::remove_if(w.spawns.begin(), w.spawns.end(),
                                      [&](const auto& s) { return s.elementId == answer.elementId; }),
                       w.spawns.end());
    if (before)
        UE_LOGI("placed_end_wait: key '%s' answered, ended eid=%u -- %zu of %zu waiting spawns dropped", it->first.c_str(),
                answer.elementId, before - w.spawns.size(), before);
    if (--w.ends > 0) return {};
    std::vector<coop::net::PropSpawnPayload> out = std::move(w.spawns);
    g_waiting.erase(it);
    return out;
}

bool OnElementEnded(uint32_t eid) {
    if (g_waiting.empty() || eid == 0) return false;
    bool dropped = false;
    for (auto& [key, w] : g_waiting) {
        const auto end = std::remove_if(w.spawns.begin(), w.spawns.end(), [eid](const auto& s) { return s.elementId == eid; });
        if (end == w.spawns.end()) continue;
        w.spawns.erase(end, w.spawns.end());
        dropped = true;
        UE_LOGI("placed_end_wait: eid=%u under key '%s' ended while its spawn waited -- the spawn is dropped", eid, key.c_str());
    }
    return dropped;
}

void Reset() { g_waiting.clear(); }

namespace dev {
uint32_t Met() { return g_met; }
}  // namespace dev

}  // namespace coop::props::placed_end_wait
