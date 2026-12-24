// coop/printer_model/model_rows.h -- the rows of the models that cross: the judgment of a row at a guest's receive edge,
// the host's table of the files it has made and the guest's table of what the host told it and what names it, both
// bounded. Pure: no engine object; its owner's thread.

#pragma once

#include "coop/content_fetch/fetch_types.h"
#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace coop::printer_model {

using coop::content_fetch::Id;

inline constexpr size_t   kRowsMax = 64;
inline constexpr uint64_t kRowsMaxBytes = 512ull << 20;
inline constexpr size_t   kGuestNamesMax = 256;  // the (hash, name) pairs a guest checks its own folder for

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

// What this player's own folder of a model name is to a hash.
enum class Own : uint8_t { Checking, Yes, No };

// The guest's table. A row is offered (announced) when a job or object named it under a name whose own folder is not the
// host's, or when nothing named it by the host's end of the list; that end is held while any own folder is being checked.
class GuestRows {
public:
    struct Name {
        std::wstring name;
        Own own = Own::Checking;
    };
    struct Row {
        bool has = false;       // the host told it; else it is only named
        Id id{};
        uint32_t bytes = 0;
        bool announced = false;
        std::vector<Name> names;
        // The file the host told, or null while the row is only named.
        const Id* File() const { return has ? &id : nullptr; }
    };
    // What a call changed, for its caller to act on in this order.
    struct Due {
        struct File {
            Id id{};
            uint32_t bytes = 0;
        };
        std::vector<Id> withdraw;
        std::vector<File> announce;
        bool listEnd = false;  // the host's end of the list goes on now
    };

    // A row the host told. False when it is past a bound (kRowsMax rows, kRowsMaxBytes named) and dropped.
    bool Add(uint64_t hash, const Id& id, uint32_t bytes, Due& due);
    // A job or object names `hash` under `name`. True when a check of the own folder is to start.
    bool Named(uint64_t hash, const std::wstring& name, Due& due);
    // That check ended.
    void Checked(uint64_t hash, const std::wstring& name, bool own, Due& due);
    // The host's end of the list arrived.
    void ListEnd(Due& due);
    void Clear();

    const Row* Find(uint64_t hash) const;
    const Name* Find(uint64_t hash, const std::wstring& name) const;
    const std::map<uint64_t, Row>& All() const { return rows_; }

private:
    bool Wanted(const Row& row) const;
    void Sync(Row& row, Due& due);
    void Release(Due& due);

    std::map<uint64_t, Row> rows_;  // by folder hash
    size_t told_ = 0, names_ = 0, checking_ = 0;
    uint64_t bytes_ = 0;            // of the rows told
    bool ended_ = false, held_ = false;
};

}  // namespace coop::printer_model
