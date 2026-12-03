// coop/save/save_receive.h -- the client's end of the Save stream, for save_transfer.cpp (the host's end) and the
// save_transfer selftest: the Save type's sink, the Begin's meta both ends read, and the client state the join polls
// (its public calls are declared in coop/save/save_transfer.h and defined in save_receive.cpp).

#pragma once

#include "coop/net/bulk/bulk_types.h"
#include "coop/net/protocol.h"
#include "coop/save/save_transfer.h"
#include "coop/props/save_identity_map.h"

#include <cstdint>
#include <filesystem>

namespace coop::save_transfer {

// The Save stream's Begin meta, both ends.
#pragma pack(push, 1)
struct SaveMeta {
    uint8_t  gameMode;      // the host's enum_gamemode ordinal (story = 0); the zcoop_ slot prefix names no mode
    uint8_t  pad[3];        // zero
    uint32_t sidecarBytes;  // the leading bytes of the stream that are the identity sidecar (index-to-eid map); 0 = none
};
#pragma pack(pop)
static_assert(sizeof(SaveMeta) == 8 && sizeof(SaveMeta) <= coop::net::bulk::kMetaBytes,
              "the Save's meta must fit the Begin's");

// What the sink's Validate (the worker) hands to its Apply (the game thread).
struct SaveResult {
    bool     empty = false;   // the host has no save: nothing was staged
    uint32_t totalBytes = 0;  // the whole stream: sidecar + .sav
    uint32_t sidecarBytes = 0;
    std::filesystem::path stage;
    coop::save_identity_map::IdMap map;
    bool     hasMap = false;
};

// The Save type's sink, registered by Install.
coop::net::bulk::Sink& SaveSink();

// The session the client's request goes out on; set once by Install.
void SetClientSession(coop::net::Session* session);

// The client's per-arm state back to Idle (its refusal, its totals; the admitted stream's name stays until the next arm), nothing else.
void ResetClientState();

// The client half of the disconnect: ResetClientState, the identity bind's map, this instance's slot file.
void ResetClient();

// Deletes `p` if it exists, and says so.
void DeleteFileLogged(const std::filesystem::path& p);

}  // namespace coop::save_transfer
