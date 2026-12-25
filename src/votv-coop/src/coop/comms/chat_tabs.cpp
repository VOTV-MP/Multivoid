// coop/comms/chat_tabs.cpp -- see coop/comms/chat_tabs.h.

#include "coop/comms/chat_tabs.h"

#include "coop/comms/chat_table.h"

#include <atomic>
#include <optional>

namespace coop::chat_tabs {
namespace {

using coop::chat_channels::Channel;
using coop::chat_channels::kMaxRows;
using coop::chat_channels::Table;

// The row of `after` that each row of `before` goes on as, or -1: the row with its id, else, for the main row and a row
// with a tab, a row of an alike name that no row of `before` has by its id and no earlier one has taken.
std::array<int, kMaxRows> Successors(const Table& before, const Table& after) {
    std::array<int, kMaxRows> as;
    as.fill(-1);
    std::array<bool, kMaxRows> taken{};
    const size_t olds = before.rows.size(), news = after.rows.size();
    for (size_t i = 0; i < olds; ++i) {
        for (size_t j = 0; j < news; ++j) {
            if (after.rows[j].id != before.rows[i].id) continue;
            as[i] = static_cast<int>(j);
            taken[j] = true;
            break;
        }
    }
    for (size_t i = 0; i < olds; ++i) {
        if (as[i] >= 0 || (i != 0 && !before.rows[i].tab)) continue;
        for (size_t j = 0; j < news; ++j) {
            if (taken[j] || !coop::chat_channels::Alike(before.rows[i], after.rows[j])) continue;
            as[i] = static_cast<int>(j);
            taken[j] = true;
            break;
        }
    }
    return as;
}

Model g_model;                        // game thread, as the two below
std::optional<uint32_t> g_table;      // chat_table's revision g_model follows
uint32_t g_revision = 0;
std::atomic<bool> g_startOver{false};
constinit void (*g_followed)(const std::vector<Rename>& renames) = nullptr;   // SetLineKeeper; set as the program loads

}  // namespace

int Model::Find(uint16_t tab) const {
    for (int i = 0; i < count_; ++i)
        if (Id(i) == tab) return i;
    return -1;
}

std::vector<Rename> Model::Follow(const Table& table) {
    std::vector<Rename> renames;
    Model next;
    next.table_ = table;
    next.barOpen_ = barOpen_;
    for (size_t i = 0; i < table.rows.size() && next.count_ < kMaxRows; ++i)
        if (i == 0 || table.rows[i].tab) next.ids_[static_cast<size_t>(next.count_++)] = table.rows[i].id;
    next.open_ = next.Main();

    if (Drawn()) {
        const std::array<int, kMaxRows> as = Successors(table_, table);
        for (size_t i = 0; i < table_.rows.size(); ++i) {
            const int tab = Find(table_.rows[i].id);
            if (tab < 0 || as[i] < 0) continue;
            const uint16_t from = Id(tab);
            const uint16_t to = table.rows[static_cast<size_t>(as[i])].id;
            const int into = next.Find(to);
            if (into < 0) continue;   // no tab there: the lines are the main tab's
            next.unread_[static_cast<size_t>(into)] += unread_[static_cast<size_t>(tab)];
            if (open_ == from) next.open_ = to;
            if (to != from) renames.push_back({from, to});
        }
    }
    if (!next.Drawn()) next.unread_ = {};
    else if (next.barOpen_) next.unread_[static_cast<size_t>(next.Find(next.open_))] = 0;
    *this = std::move(next);
    return renames;
}

int Model::IndexFor(uint16_t channel) const {
    const int i = Find(channel);
    return i < 0 ? 0 : i;
}

int Model::Unread(uint16_t tab) const {
    const int i = Find(tab);
    return i < 0 ? 0 : unread_[static_cast<size_t>(i)];
}

void Model::SetOpen(uint16_t tab) {
    const int i = Find(tab);
    if (i < 0) return;
    open_ = tab;
    if (barOpen_) unread_[static_cast<size_t>(i)] = 0;
}

void Model::Next() {
    if (count_ > 0) SetOpen(Id((IndexFor(open_) + 1) % count_));
}

void Model::SetBarOpen(bool open) {
    barOpen_ = open;
    if (open) SetOpen(open_);
}

void Model::Born(uint16_t channel) {
    if (!Drawn()) return;
    const int i = IndexFor(channel);
    if (barOpen_ && Id(i) == open_) return;
    ++unread_[static_cast<size_t>(i)];
}

void Follow() {
    const uint32_t table = coop::chat_table::Revision();
    if (g_table == table) return;
    g_table = table;
    if (g_startOver.exchange(false)) {
        // The bar stays up or shut as it is; the rest starts from no table.
        const bool barOpen = g_model.BarOpen();
        g_model = Model{};
        g_model.SetBarOpen(barOpen);
    }
    // The model is whole before the keeper is told, since the keeper asks it where a line stands.
    const std::vector<Rename> renames = g_model.Follow(*coop::chat_table::Current());
    if (g_followed) g_followed(renames);
    ++g_revision;
}

void SetLineKeeper(void (*followed)(const std::vector<Rename>& renames)) { g_followed = followed; }

const Model& Now() {
    Follow();
    return g_model;
}

void SetOpen(uint16_t tab) {
    Follow();
    g_model.SetOpen(tab);
    ++g_revision;
}

void Next() {
    Follow();
    g_model.Next();
    ++g_revision;
}

void SetBarOpen(bool open) {
    Follow();
    g_model.SetBarOpen(open);
    ++g_revision;
}

void Born(uint16_t channel) {
    Follow();
    if (!g_model.Drawn()) return;   // nothing counted, nothing moved
    g_model.Born(channel);
    ++g_revision;
}

uint32_t Revision() { return g_revision; }

void Reset() { g_startOver.store(true); }

}  // namespace coop::chat_tabs
