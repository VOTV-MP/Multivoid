// coop/printer_model/model_rows.h -- the rows of the models that cross: the host's table of the files it has made,
// bounded, and the judgment of a row at a guest's receive edge. Pure: no engine object; its owner's thread.

#pragma once

#include "coop/content_fetch/fetch_types.h"
#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace coop::printer_model {

using coop::content_fetch::Id;

inline constexpr size_t   kRowsMax = 64;
inline constexpr uint64_t kRowsMaxBytes = 512ull << 20;

// A PrinterModelRow as a guest takes it: from the host alone, of exactly the row's size, naming a folder's hash and a
// file of 1 to kFileMaxBytes bytes. Nothing of the payload is used when it answers false.
bool AcceptRow(bool isClient, int senderSlot, const void* payload, size_t len, coop::net::PrinterModelRowPayload& out);

struct HostRow {
    uint64_t hash = 0;            // the folder's, as jobs and objects carry it
    Id       id{};                // the file's SHA-256
    uint32_t bytes = 0;
    std::filesystem::path file;   // in the work area
    bool     sent = false;        // told to the peers connected
};

// The host's table, oldest first.
class HostRows {
public:
    using Serving = bool (*)(const Id& id);  // the file is on its way to a peer

    // Adds `row`. Past a bound, the oldest rows whose file is not on its way go, into `out`; the new one stays.
    void Add(HostRow row, Serving serving, std::vector<HostRow>& out);
    const HostRow* ByHash(uint64_t hash) const;
    const HostRow* ById(const Id& id) const;
    void Erase(uint64_t hash);
    void Clear();
    std::vector<HostRow>& All() { return rows_; }
    bool Empty() const { return rows_.empty(); }

private:
    std::vector<HostRow> rows_;
    uint64_t bytes_ = 0;
};

}  // namespace coop::printer_model
