// coop/player_data/data_home.cpp -- see coop/player_data/data_home.h.

#include "coop/player_data/data_home.h"

#include <atomic>
#include <mutex>

namespace coop::data_home {
namespace {

// Written once before g_settled is set. Homes and seal rules are answered from it freely: what they read, the
// lists of old copies and of what is used from the mod's folder among it, does not change after that. What is
// still to be told changes later, under g_mu.
Table g_table;
bool g_judgeSeals = true;
std::atomic<bool> g_settled{false};
std::mutex g_mu;

}  // namespace

void Settle(const std::wstring& modDir, const std::wstring& dataDir, HashFn hash, const std::string& binding,
            bool judgeSeals) {
    if (g_settled.load(std::memory_order_acquire)) return;
    g_table = Adopt(modDir, dataDir, hash, binding);
    g_judgeSeals = judgeSeals;
    g_settled.store(true, std::memory_order_release);
}

Home Of(const std::wstring& unit) {
    if (!g_settled.load(std::memory_order_acquire)) return {};
    return HomeIn(g_table, unit);
}

std::wstring PathOf(const std::wstring& unit) {
    const Home home = Of(unit);
    return home.folder.empty() ? std::wstring() : home.folder + L"\\" + unit;
}

home_seal::Rule SealRuleOf(const std::wstring& unit) {
    if (!g_settled.load(std::memory_order_acquire)) return {};
    home_seal::Rule rule = SealRuleIn(g_table, unit);
    if (!g_judgeSeals) rule.judged = false;   // an old copy stays one
    return rule;
}

std::wstring ModFolder() {
    return g_settled.load(std::memory_order_acquire) ? g_table.mod : std::wstring();
}

std::wstring DataFolder() {
    return g_settled.load(std::memory_order_acquire) ? g_table.data : std::wstring();
}

Pending ToTell() {
    if (!g_settled.load(std::memory_order_acquire)) return {};
    std::lock_guard<std::mutex> hold(g_mu);
    return g_table.pending;
}

void MarkTold(const std::wstring& unit) {
    if (!g_settled.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> hold(g_mu);
    Told(g_table, unit);
}

bool AnswerGone(bool take) {
    if (!g_settled.load(std::memory_order_acquire)) return false;
    std::lock_guard<std::mutex> hold(g_mu);
    return Answer(g_table, take);
}

}  // namespace coop::data_home
