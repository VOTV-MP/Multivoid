// harness/boot_selftests.cpp -- see harness/boot_selftests.h.

#include "harness/boot_selftests.h"

#include "coop/config/config.h"
#include "coop/config/config_registry.h"
#include "coop/content_store/content_store.h"
#include "coop/model_catalog/model_catalog.h"
#include "coop/mod_data/data_place.h"
#include "coop/net/peer_identity.h"
#include "coop/net/sha256.h"
#include "coop/photo/album_sync.h"
#include "coop/player/player_profile_store.h"
#include "coop/voice/echo_canceller.h"
#include "coop/voice/toy_voice_table.h"

namespace harness::boot_selftests {

void Run() {
    // The binding that decides whether a key file is this machine's, checked on pinned vectors before
    // the key is read (coop/net/peer_identity.h): pure, microseconds, impossible to switch off.
    coop::net::peer_identity::RunBindingSelftest();
    // What a folder for the player's files must be, on scratch folders.
    coop::data_place::RunSelftest(coop::config::ResolveFlag(coop::config_registry::rows::place_walks));
    // The store of downloaded files, on a store of its own in a scratch folder.
    coop::content_store::RunSelftest(&coop::net::Sha256);
    coop::player_profile_store::RunSetSelftest();  // a set meeting a save name again, on scratch folders
    coop::model_catalog::RunSelftest();  // the model catalog's rules, and its cache on scratch folders
    coop::voice::RunNextReadSelftest();  // where the echo filter reads its reference ring next
    coop::voice::toy::RunSelftest();  // the rules of the repeater toy's voice
    coop::album_sync::RunSelftest();  // the photo album's ledger orders, numbers, limits and paces
}

}  // namespace harness::boot_selftests
