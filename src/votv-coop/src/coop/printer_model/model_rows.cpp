// coop/printer_model/model_rows.cpp -- see coop/printer_model/model_rows.h.

#include "coop/printer_model/model_rows.h"

#include "coop/printer_model/model_file.h"

#include <cstring>
#include <utility>

namespace coop::printer_model {

bool AcceptRow(bool isClient, int senderSlot, const void* payload, size_t len, coop::net::PrinterModelRowPayload& out) {
    if (!isClient || senderSlot != 0 || !payload || len != sizeof(out)) return false;
    coop::net::PrinterModelRowPayload row;
    std::memcpy(&row, payload, sizeof(row));
    if (row.hash == 0 || row.bytes < 1 || row.bytes > kFileMaxBytes) return false;
    out = row;
    return true;
}

void HostRows::Add(HostRow row, Serving serving, std::vector<HostRow>& out) {
    Erase(row.hash);
    bytes_ += row.bytes;
    rows_.push_back(std::move(row));
    for (size_t i = 0; i + 1 < rows_.size() && (rows_.size() > kRowsMax || bytes_ > kRowsMaxBytes);) {
        if (serving && serving(rows_[i].id)) {
            ++i;
            continue;
        }
        bytes_ -= rows_[i].bytes;
        out.push_back(std::move(rows_[i]));
        rows_.erase(rows_.begin() + i);
    }
}

const HostRow* HostRows::ByHash(uint64_t hash) const {
    for (const HostRow& r : rows_)
        if (r.hash == hash) return &r;
    return nullptr;
}

const HostRow* HostRows::ById(const Id& id) const {
    for (const HostRow& r : rows_)
        if (r.id == id) return &r;
    return nullptr;
}

void HostRows::Erase(uint64_t hash) {
    for (auto it = rows_.begin(); it != rows_.end(); ++it) {
        if (it->hash != hash) continue;
        bytes_ -= it->bytes;
        rows_.erase(it);
        return;
    }
}

void HostRows::Clear() {
    rows_.clear();
    bytes_ = 0;
}

}  // namespace coop::printer_model
