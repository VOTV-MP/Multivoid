// coop/player_data/player_data_dir.cpp -- see coop/player_data/player_data_dir.h.

#include "coop/player_data/player_data_dir.h"

#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <filesystem>
#include <mutex>
#include <system_error>

namespace coop::player_data {

namespace {

std::mutex g_mu;
State g_state = State::Unknown;  // under g_mu
std::wstring g_root;             // under g_mu

// The first answer stands: a reader that has acted on it never sees another. True when this was it.
bool Set(State state, const std::wstring& root) {
    std::lock_guard<std::mutex> hold(g_mu);
    if (g_state != State::Unknown) return false;
    g_state = state;
    g_root = root;
    return true;
}

}  // namespace

void Publish(const std::string& named, const std::wstring& saveGamesDir) {
    std::wstring dir;
    if (!named.empty())
        dir = coop::text::FromUtf8Lossy(named.data(), named.size());
    else if (!saveGamesDir.empty())
        dir = saveGamesDir + kFolderName;
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    if (dir.empty()) {
        UE_LOGW("player_data: the engine named no SaveGames folder -- nothing of the player's is written there");
        Set(State::Unusable, {});
        return;
    }
    std::error_code made, seen;
    std::filesystem::create_directories(dir, made);
    if (!std::filesystem::is_directory(dir, seen)) {
        UE_LOGW("player_data: the folder %ls cannot be made (error %d) -- nothing of the player's is written there",
                dir.c_str(), made.value());
        Set(State::Unusable, {});
        return;
    }
    UE_LOGI("player_data: folder %ls", dir.c_str());
    Set(State::Ready, dir);
}

State Root(std::wstring& out) {
    std::lock_guard<std::mutex> hold(g_mu);
    if (g_state == State::Ready) out = g_root;
    return g_state;
}

PublishOnExit::~PublishOnExit() {
    if (Set(State::Unusable, {}))
        UE_LOGW("player_data: the folder was never published -- nothing of the player's is written there");
}

}  // namespace coop::player_data
