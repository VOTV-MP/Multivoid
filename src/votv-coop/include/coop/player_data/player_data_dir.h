// coop/player_data/player_data_dir.h -- where the mod keeps what has to outlive its own folder, which a
// mod manager empties at every update: `multivoid` in the game's SaveGames. The engine names SaveGames
// on the game thread only, so the answer is published once at boot and read from any thread. The [dev]
// row player_data_dir names another folder, so two games on one PC can be two players. No engine
// call and no setting is read here: the caller brings both answers, since this stands in the net
// library, under the identity that waits for it.

#pragma once

#include <string>

namespace coop::player_data {

// The folder's name under SaveGames.
inline constexpr const wchar_t* kFolderName = L"multivoid";

enum class State {
    Unknown,   // not published yet
    Ready,     // the folder exists
    Unusable,  // the engine named none, or it cannot be made: nothing of the player's is written there
};

// Publishes the folder, once: `named` (UTF-8, the [dev] row's value) when not empty, else `multivoid`
// under `saveGamesDir` (the engine's SaveGames folder with its trailing separator, "" when the engine
// named none or there is no game), created when absent.
void Publish(const std::string& named, const std::wstring& saveGamesDir);

// Any thread. `out` is written only on Ready: the folder, without a trailing separator.
State Root(std::wstring& out);

// Held by the task that publishes: when it ends with nothing published, a fault or an exception
// included, the folder is published as Unusable, so nothing waits forever.
struct PublishOnExit {
    PublishOnExit() = default;
    ~PublishOnExit();
    PublishOnExit(const PublishOnExit&) = delete;
    PublishOnExit& operator=(const PublishOnExit&) = delete;
};

}  // namespace coop::player_data
