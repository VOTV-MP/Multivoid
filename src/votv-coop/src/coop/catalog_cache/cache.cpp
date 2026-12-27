// coop/catalog_cache/cache.cpp -- see cache.h.

#include "cache.h"

#include "cache_files.h"

#include "coop/atomic_file/atomic_file.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cwchar>
#include <tuple>
#include <utility>

namespace coop::catalog_cache {
namespace {

uint8_t RankOf(const std::wstring& rel) {
    if (files::IsListName(rel)) return kRankList;
    return rel.back() == L's' ? kRankSmall : kRankLarge;
}

}  // namespace

std::vector<std::wstring> PlanEviction(std::vector<Kept> kept, uint64_t bound, const std::wstring& keep) {
    uint64_t total = 0;
    for (const Kept& file : kept) total += file.size;
    if (total <= bound) return {};
    std::sort(kept.begin(), kept.end(), [](const Kept& a, const Kept& b) {
        return std::tie(a.rank, a.day, a.rel) < std::tie(b.rank, b.day, b.rel);
    });
    std::vector<std::wstring> go;
    for (const Kept& file : kept) {
        if (total <= bound) break;
        if (file.rank == kRankList || file.rel == keep) continue;
        total -= file.size;
        go.push_back(file.rel);
    }
    return go;
}

Cache::Cache(std::wstring root, uint64_t bound) : root_(std::move(root)), bound_(bound) {}

bool Cache::Reachable(const std::wstring& rel) const {
    if (files::IsLink(root_)) return false;
    const size_t slash = rel.find(L'\\');
    return slash == std::wstring::npos || !files::IsLink(root_ + L"\\" + rel.substr(0, slash));
}

std::map<std::wstring, Kept> Cache::Walk() const {
    std::map<std::wstring, Kept> out;
    if (root_.empty() || files::IsLink(root_)) return out;
    const auto put = [&out](const std::wstring& rel, const files::Listed& file) {
        out[rel] = Kept{rel, file.size, files::DayOf(file.date), RankOf(rel)};
    };
    std::vector<files::Listed> entries, inside;
    files::List(root_, entries);
    for (const files::Listed& entry : entries) {
        const std::wstring path = root_ + L"\\" + entry.name;
        unsigned long pid = 0;
        if (entry.plain) {
            if (files::IsListName(entry.name)) put(entry.name, entry);
            else if (files::ParseTemp(entry.name, true, pid) && !atomic_file::ProcessRunning(pid)) files::Delete(path);
            continue;
        }
        if (!entry.folder || entry.link) continue;
        if (files::ParseWork(entry.name, pid)) {
            if (!atomic_file::ProcessRunning(pid)) files::DeleteWork(path);
            continue;
        }
        if (!files::IsBucket(entry.name)) continue;
        files::List(path, inside);
        for (const files::Listed& file : inside) {
            if (!file.plain) continue;
            Key key;
            if (files::ParseKept(file.name, key)) {
                // A file in another folder than its name says is one no read would find.
                if (files::BucketOf(key.name) == entry.name) put(entry.name + L"\\" + file.name, file);
            } else if (files::ParseTemp(file.name, false, pid) && !atomic_file::ProcessRunning(pid)) {
                files::Delete(path + L"\\" + file.name);
            }
        }
    }
    return out;
}

void Cache::EnsureScanned() {
    std::call_once(scanned_, [this] {
        std::lock_guard<std::mutex> io(io_);
        std::map<std::wstring, Kept> found = Walk();
        {
            std::lock_guard<std::mutex> lk(mu_);
            index_ = std::move(found);
        }
        Trim(std::wstring());
    });
}

void Cache::Trim(const std::wstring& keep) {
    std::vector<Kept> all;
    {
        std::lock_guard<std::mutex> lk(mu_);
        all.reserve(index_.size());
        for (const auto& item : index_) all.push_back(item.second);
    }
    for (const std::wstring& rel : PlanEviction(std::move(all), bound_, keep)) Drop(rel);
}

bool Cache::Read(const std::wstring& rel, size_t most, std::string& bytes) {
    bytes.clear();
    if (root_.empty()) return false;
    EnsureScanned();
    if (!Reachable(rel)) return false;
    const uint64_t now = files::Now();
    const files::ReadEnd end = files::ReadWhole(root_ + L"\\" + rel, most, bytes, now);
    if (end == files::ReadEnd::TooBig) Drop(rel);
    std::lock_guard<std::mutex> lk(mu_);
    if (end == files::ReadEnd::Gone) index_.erase(rel);
    if (end != files::ReadEnd::Ok) return false;
    index_[rel] = Kept{rel, bytes.size(), files::DayOf(now), RankOf(rel)};
    return true;
}

bool Cache::Keep(const std::wstring& rel, std::string_view bytes) {
    if (root_.empty()) return false;
    EnsureScanned();
    std::lock_guard<std::mutex> io(io_);
    const size_t slash = rel.find(L'\\');
    if (!files::MakeFolder(root_) || files::IsLink(root_)) return false;
    if (slash != std::wstring::npos && !files::MakeFolder(root_ + L"\\" + rel.substr(0, slash))) return false;
    if (!Reachable(rel)) return false;
    const atomic_file::Result written =
        atomic_file::Write(root_ + L"\\" + rel, bytes, atomic_file::Mode::Replace, atomic_file::Sync::Cached);
    if (!written.ok()) {
        UE_LOGW("catalog_cache: a file was not kept: %s", atomic_file::Describe(written).c_str());
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(mu_);
        index_[rel] = Kept{rel, bytes.size(), files::DayOf(files::Now()), RankOf(rel)};
    }
    Trim(rel);
    return true;
}

void Cache::Drop(const std::wstring& rel) {
    if (root_.empty() || !Reachable(rel) || !files::Delete(root_ + L"\\" + rel)) return;
    std::lock_guard<std::mutex> lk(mu_);
    index_.erase(rel);
}

std::wstring Cache::MakeWorkFolder() {
    static std::atomic<uint32_t> s_number{0};
    if (root_.empty()) return {};
    std::lock_guard<std::mutex> io(io_);
    if (!files::MakeFolder(root_) || files::IsLink(root_)) return {};
    // A number already taken is a folder a dead process of the same id left: the next one is tried.
    for (int tries = 0; tries < 100; ++tries) {
        wchar_t name[40] = {};
        std::swprintf(name, 40, L"\\work-%lu-%u", ::GetCurrentProcessId(), s_number.fetch_add(1) + 1);
        const std::wstring folder = root_ + name;
        if (::CreateDirectoryW(folder.c_str(), nullptr)) return folder;
        if (::GetLastError() != ERROR_ALREADY_EXISTS) break;
    }
    return {};
}

Totals Cache::Count() {
    Totals totals;
    if (root_.empty()) return totals;
    EnsureScanned();
    std::lock_guard<std::mutex> lk(mu_);
    totals.files = index_.size();
    for (const auto& item : index_) totals.bytes += item.second.size;
    return totals;
}

void Cache::Clear() {
    if (root_.empty()) return;
    EnsureScanned();
    std::lock_guard<std::mutex> io(io_);
    if (!files::DeleteOwnAt(root_)) UE_LOGW("catalog_cache: not every file of the model catalog was deleted");
    std::map<std::wstring, Kept> left = Walk();
    std::lock_guard<std::mutex> lk(mu_);
    index_.swap(left);
}

}  // namespace coop::catalog_cache
