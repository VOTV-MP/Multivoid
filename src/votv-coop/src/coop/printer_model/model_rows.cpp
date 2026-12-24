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

bool GuestRows::Wanted(const Row& row) const {
    if (!row.has) return false;
    if (row.names.empty()) return ended_;
    bool checking = false;
    for (const Name& n : row.names) {
        if (n.own == Own::No) return true;
        checking = checking || n.own == Own::Checking;
    }
    return checking && row.announced;
}

void GuestRows::Sync(Row& row, Due& due) {
    const bool wanted = Wanted(row);
    if (wanted == row.announced) return;
    row.announced = wanted;
    if (wanted) {
        due.announce.push_back({row.id, row.bytes});
        return;
    }
    for (const auto& [hash, other] : rows_)
        if (other.announced && other.id == row.id) return;  // another row still offers the file
    due.withdraw.push_back(row.id);
}

bool GuestRows::Add(uint64_t hash, const Id& id, uint32_t bytes, Due& due) {
    Row& row = rows_[hash];
    if (row.has) {
        bytes_ -= row.bytes;
        --told_;
    }
    if (told_ >= kRowsMax || bytes_ + bytes > kRowsMaxBytes) {
        if (row.has) {
            row.has = false;
            Sync(row, due);
        }
        if (row.names.empty()) rows_.erase(hash);
        return false;
    }
    const bool again = row.has && row.id == id && row.announced;
    if (row.has && row.id != id) {
        row.has = false;
        Sync(row, due);  // the old file is withdrawn
    }
    row.has = true;
    row.id = id;
    row.bytes = bytes;
    bytes_ += bytes;
    ++told_;
    if (again) due.announce.push_back({id, bytes});  // a row told again is offered again, which opens a denied ask
    else Sync(row, due);
    return true;
}

bool GuestRows::Named(uint64_t hash, const std::wstring& name, Due& due) {
    if (Find(hash, name) || names_ >= kGuestNamesMax) return false;
    Row& row = rows_[hash];
    row.names.push_back({name, Own::Checking});
    ++names_;
    ++checking_;
    Sync(row, due);
    return true;
}

void GuestRows::Checked(uint64_t hash, const std::wstring& name, bool own, Due& due) {
    const auto it = rows_.find(hash);
    if (it == rows_.end()) return;
    for (Name& n : it->second.names) {
        if (n.name != name || n.own != Own::Checking) continue;
        n.own = own ? Own::Yes : Own::No;
        --checking_;
        Sync(it->second, due);
        if (checking_ == 0 && held_) Release(due);
        return;
    }
}

void GuestRows::Release(Due& due) {
    held_ = false;
    ended_ = true;
    for (auto& [hash, row] : rows_) Sync(row, due);
    due.listEnd = true;
}

void GuestRows::ListEnd(Due& due) {
    if (checking_) held_ = true;
    else Release(due);
}

void GuestRows::Clear() {
    rows_.clear();
    told_ = names_ = checking_ = 0;
    bytes_ = 0;
    ended_ = held_ = false;
}

const GuestRows::Row* GuestRows::Find(uint64_t hash) const {
    const auto it = rows_.find(hash);
    return it == rows_.end() ? nullptr : &it->second;
}

const GuestRows::Name* GuestRows::Find(uint64_t hash, const std::wstring& name) const {
    if (const Row* const row = Find(hash))
        for (const Name& n : row->names)
            if (n.name == name) return &n;
    return nullptr;
}

}  // namespace coop::printer_model
