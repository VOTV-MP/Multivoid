// coop/content_policy/host_offer.cpp -- see coop/content_policy/host_offer.h.

#include "coop/content_policy/host_offer.h"

#include <algorithm>
#include <vector>

namespace coop::content_policy::host_offer {
namespace {

HasFn g_has[kKindCount] = {};            // game thread only
std::vector<ChangedFn> g_subscribers;    // game thread only

}  // namespace

void RegisterHostOffer(Kind kind, HasFn has) {
    if (kind < Kind::Count) g_has[static_cast<size_t>(kind)] = has;
}

void NotifyHostOfferChanged() {
    // A copy: a subscriber that subscribes another must not invalidate the walk.
    const std::vector<ChangedFn> walk = g_subscribers;
    for (ChangedFn fn : walk) fn();
}

bool AnyHostOffer() {
    for (HasFn has : g_has)
        if (has && has()) return true;
    return false;
}

void SubscribeHostOffer(ChangedFn fn) {
    if (!fn || std::find(g_subscribers.begin(), g_subscribers.end(), fn) != g_subscribers.end()) return;
    g_subscribers.push_back(fn);
}

}  // namespace coop::content_policy::host_offer
