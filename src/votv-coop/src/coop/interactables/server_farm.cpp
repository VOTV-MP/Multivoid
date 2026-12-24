// coop/interactables/server_farm.cpp -- see coop/interactables/server_farm.h.

#include "coop/interactables/server_farm.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/net/wire_key_util.h"  // FnvKey

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/devices/serverbox.h"

#include <algorithm>
#include <cwctype>
#include <unordered_map>

namespace coop::server_farm {
namespace {

namespace R  = ue_wrap::reflection;
namespace SB = ue_wrap::serverbox;

// Game thread. A name's text never changes, so its id is made at its first sight alone.
std::unordered_map<uint64_t, uint32_t> g_idByName;
std::set<uint32_t> g_saidDouble;  // the ids two boxes held, each said once

uint32_t IdOfName(const R::FName& name) {
    const uint64_t bits = (static_cast<uint64_t>(static_cast<uint32_t>(name.ComparisonIndex)) << 32) |
                          static_cast<uint32_t>(name.Number);
    if (const auto it = g_idByName.find(bits); it != g_idByName.end()) return it->second;
    const std::wstring text = R::ToString(name);
    if (text.empty()) return 0;  // the name did not read: asked again at the next call
    const uint32_t id = IdOfKey(text);
    g_idByName.emplace(bits, id);
    return id;
}

// [dev] farm_red=list: the boxes of the gamemode's list alone.
bool ListOnly() {
    static const bool on = [] {
        const bool red = coop::config::ResolveString(coop::config_registry::rows::farm_red) == "list";
        if (red) UE_LOGW("server_farm: [dev] farm_red=list -- a box the server list lacks is not named");
        return red;
    }();
    return on;
}

}  // namespace

uint32_t IdOfKey(const std::wstring& key) {
    std::wstring lower = key;
    for (wchar_t& c : lower) c = static_cast<wchar_t>(std::towlower(c));
    if (lower.empty() || lower == L"none") return 0;
    return static_cast<uint32_t>(coop::net::FnvKey(lower));
}

std::vector<uint32_t> KeepNamed(std::vector<Box>& boxes, std::set<uint32_t>& said) {
    std::vector<uint32_t> fresh;
    for (size_t i = 0; i < boxes.size(); ++i) {
        const uint32_t id = boxes[i].id;
        if (id == 0) continue;
        bool doubled = false;
        for (size_t j = i + 1; j < boxes.size(); ++j) {
            if (boxes[j].id != id) continue;
            boxes[j].id = 0;
            doubled = true;
        }
        if (!doubled) continue;
        boxes[i].id = 0;
        if (said.insert(id).second) fresh.push_back(id);
    }
    boxes.erase(std::remove_if(boxes.begin(), boxes.end(), [](const Box& b) { return b.id == 0; }), boxes.end());
    return fresh;
}

void Read(std::vector<Box>& out) {
    out.clear();
    static std::vector<SB::FarmBox> farm;  // reused: a poll allocates nothing in the steady state
    SB::ReadFarm(farm);
    const bool listOnly = ListOnly();
    for (const SB::FarmBox& b : farm)
        if (!listOnly || b.listed) out.push_back({b.box, IdOfName(b.key)});
    for (const uint32_t id : KeepNamed(out, g_saidDouble))
        UE_LOGW("server_farm: two live boxes carry the id %08x -- neither is named in any message", id);
}

void* In(const std::vector<Box>& farm, uint32_t id) {
    for (const Box& b : farm)
        if (b.id == id) return b.box;
    return nullptr;
}

uint32_t IdOf(void* box) {
    if (!box) return 0;
    static std::vector<Box> farm;
    Read(farm);
    for (const Box& b : farm)
        if (b.box == box) return b.id;
    return 0;
}

void* ById(uint32_t id) {
    static std::vector<Box> farm;
    Read(farm);
    return In(farm, id);
}

}  // namespace coop::server_farm
