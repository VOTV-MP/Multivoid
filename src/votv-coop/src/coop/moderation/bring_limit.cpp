// coop/moderation/bring_limit.cpp -- see coop/moderation/bring_limit.h.

#include "coop/moderation/bring_limit.h"

#include <algorithm>
#include <functional>
#include <map>
#include <string>

namespace coop::moderation::bring_limit {
namespace {

// When each target was last brought by a guest. It holds one entry per player brought in a session.
std::map<std::string, long long, std::less<>>& Last() {
    static std::map<std::string, long long, std::less<>> last;
    return last;
}

}  // namespace

long long TooSoon(std::string_view targetId, long long now) {
    const auto it = Last().find(targetId);
    if (it == Last().end()) return -1;
    const long long ago = std::max<long long>(now - it->second, 0);
    return ago < kGapSeconds ? ago : -1;
}

void Note(std::string_view targetId, long long now) { Last().insert_or_assign(std::string(targetId), now); }

void OnDisconnect() { Last().clear(); }

}  // namespace coop::moderation::bring_limit
