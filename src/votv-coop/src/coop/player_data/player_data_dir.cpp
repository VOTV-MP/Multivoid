// coop/player_data/player_data_dir.cpp -- see coop/player_data/player_data_dir.h.

#include "coop/player_data/player_data_dir.h"

#include "ue_wrap/core/log.h"

#include <filesystem>
#include <mutex>
#include <system_error>

namespace coop::player_data {

namespace {

std::mutex g_mu;
bool g_published = false;        // under g_mu
State g_state = State::Unusable; // under g_mu
std::wstring g_root;             // under g_mu
bool g_ownOnly = false;          // under g_mu

// The first answer stands: a reader that has acted on it never sees another.
void Set(State state, const std::wstring& root, bool ownOnly) {
    std::lock_guard<std::mutex> hold(g_mu);
    if (g_published) return;
    g_published = true;
    g_state = state;
    g_root = root;
    g_ownOnly = ownOnly;
}

}  // namespace

void Publish(const std::wstring& named, bool ownOnly) {
    std::wstring dir = named;
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    if (dir.empty()) {
        UE_LOGW("player_data: no folder could be named -- nothing of the player's is written there");
        Set(State::Unusable, {}, ownOnly);
        return;
    }
    std::error_code made, seen;
    std::filesystem::create_directories(dir, made);
    if (!std::filesystem::is_directory(dir, seen)) {
        UE_LOGW("player_data: the folder %ls cannot be made (error %d) -- nothing of the player's is written there",
                dir.c_str(), made.value());
        Set(State::Unusable, {}, ownOnly);
        return;
    }
    UE_LOGI("player_data: folder %ls%s", dir.c_str(), ownOnly ? " (a second player's own)" : "");
    Set(State::Ready, dir, ownOnly);
}

State Root(std::wstring& out) {
    std::lock_guard<std::mutex> hold(g_mu);
    if (g_state == State::Ready) out = g_root;
    return g_state;
}

bool OwnOnly() {
    std::lock_guard<std::mutex> hold(g_mu);
    return g_ownOnly;
}

}  // namespace coop::player_data
