// coop/config/message_rules.cpp -- see coop/config/message_rules.h.

#include "coop/config/message_rules.h"

#include <cstddef>
#include <iterator>

namespace coop::config {
namespace {

namespace CR = coop::config_registry;

struct Pair {
    const CR::EnumRow* player;
    const CR::FlagRow* rule;
};
constexpr Pair kPairs[] = {
    {&CR::rows::ui_messages_joins, &CR::rows::chat_joins},
    {&CR::rows::ui_messages_connecting, &CR::rows::chat_joins},
    {&CR::rows::ui_messages_skins, &CR::rows::chat_skin_changes},
    {&CR::rows::ui_messages_shared_work, &CR::rows::chat_shared_work},
    {&CR::rows::ui_messages_host_rest, &CR::rows::chat_host_rest},
};

// A player's row listed twice would have two rules over it, and only the first would be read.
constexpr bool OneRuleEach() {
    for (size_t i = 0; i < std::size(kPairs); ++i)
        for (size_t j = i + 1; j < std::size(kPairs); ++j)
            if (kPairs[i].player == kPairs[j].player) return false;
    return true;
}
static_assert(OneRuleEach(), "a player's row has one rule of the host's over it");

}  // namespace

const CR::FlagRow* HostRowOf(const CR::Row* player) {
    for (const Pair& p : kPairs)
        if (p.player->row == player) return p.rule;
    return nullptr;
}

const CR::FlagRow* HostRowOf(const CR::EnumRow& player) { return HostRowOf(player.row); }

bool IsMessageRule(const CR::Row* row) {
    for (const Pair& p : kPairs)
        if (p.rule->row == row) return true;
    return false;
}

}  // namespace coop::config
