// coop/props/prop_birth_followers.cpp -- see coop/props/prop_birth_followers.h.

#include "coop/props/prop_birth_followers.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/interactables/drive_payload_sync.h"  // NoteClientBrought: a drive a player brings into the world
#include "coop/interactables/drive_rack_sync.h"     // NoteClientPlaced: a drive box a client placed
#include "coop/net/protocol.h"
#include "coop/props/prop_throw.h"

#include "ue_wrap/core/hot_path_guard.h"  // UE_ASSERT_GAME_THREAD
#include "ue_wrap/core/log.h"

#include <vector>

namespace coop::prop_drop_intent {
namespace {

// The consumers of the accepted births (SubscribeBirthAccepted); added once at install, game thread.
// Unbounded, as the object index keeps its listeners (Source's entity list, entitylist.h:82): a fixed table refuses its
// next consumer at boot.
std::vector<BirthAcceptedFn> g_birthSubs;

}  // namespace

bool SubscribeBirthAccepted(BirthAcceptedFn fn) {
    UE_ASSERT_GAME_THREAD("prop_drop_intent::SubscribeBirthAccepted");
    if (!fn) return false;
    for (size_t i = 0; i < g_birthSubs.size(); ++i)
        if (g_birthSubs[i] == fn) return true;
    g_birthSubs.push_back(fn);
    return true;
}

namespace detail {

void FollowAcceptedBirth(const coop::net::PropDropIntentPayload& p, uint8_t senderSlot, BirthSource source,
                         const std::wstring& key, const std::wstring& cls, void* actor) {
    // A data drive the client brought in: its row, which only that client has, is the one the host takes for it.
    coop::drive_payload_sync::NoteClientBrought(actor, senderSlot);
    // A drive box the client placed (taken out of its inventory, its key parked at the pocket): the rack lane's restore.
    coop::drive_rack_sync::NoteClientPlaced(actor, key);
    UE_LOGI("[PROP-DROP] HOST spawned client-placed prop key='%ls' cls='%ls' slot=%u at (%.1f,%.1f,%.1f) throw seq %u "
            "-- FinishSpawn watcher broadcasts it this tick",
            key.c_str(), cls.c_str(), senderSlot, p.locX, p.locY, p.locZ, static_cast<unsigned>(p.throwSeq));
    // A thrown prop is elected its thrower's syncer where the watcher would open the birth coast, once the spawn has its
    // element id (coop/props/prop_throw.h).
    const float at[3] = {p.locX, p.locY, p.locZ};
    if (p.throwSeq != 0) coop::prop_throw::NoteMark(key, senderSlot, p.throwSeq, at);
    // The seams drill's red arm (never set): the birth is not announced.
    static const bool redSkips = coop::config::ResolveEnum(coop::config_registry::rows::seams_red) == "drop";
    if (redSkips) return;
    for (size_t i = 0; i < g_birthSubs.size(); ++i) g_birthSubs[i](senderSlot, source, key, cls, actor);
}

}  // namespace detail
}  // namespace coop::prop_drop_intent
