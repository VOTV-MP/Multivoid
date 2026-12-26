// coop/player/file_skin_source.h -- what the body code, the screens and the shutdown ask about skin files: this
// player's own, and the one a server gives out. coop/skin_file answers for the first (coop/skin_file/skin_source) and
// coop/server_skins for the second; each registers itself here, so that nothing of this module includes either. Before
// that, and on a build without them, there are none.

#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace coop::file_skins {

// Whether a skin can be worn now: Making while its file is read and built.
enum class Wearable : uint8_t { Yes, Making, No };

// The answer for one skin: with Yes, its mesh and its picture's texture, live at the call.
struct Answer {
    Wearable state = Wearable::No;
    void* mesh = nullptr;
    void* texture = nullptr;
};

struct Source {
    std::string (*title)(const std::string& name) = nullptr;  // any thread
    bool (*held)(const std::string& name) = nullptr;          // game thread
    Answer (*ask)(const std::string& name) = nullptr;         // game thread
    void (*refresh)() = nullptr;                              // game thread
    void (*stop)() = nullptr;                                 // game thread
};

// Once, at boot; every function is given.
void Install(const Source& source);

// The title of the skin file `name`, UTF-8; empty when it is not known. Any thread.
std::string TitleOf(const std::string& name);

// Whether the folder holds the skin file `name`, checked and good. Game thread.
bool Held(const std::string& name);

// Whether it can be worn now; a skin asked for the first time is queued to be made. A skin made and still alive answers
// from memory. No when there is no source. Game thread.
Answer Ask(const std::string& name);

// Reads the skin folder again: the profile is shown, or a skin list is opened. Game thread.
void Refresh();

// The process is ending: the work behind the answers is told to end, and nothing is joined. Game thread.
void Stop();

// ---- the skin file a server gives out ----

struct ServerSource {
    std::string (*sharedId)(const std::string& name) = nullptr;  // game thread
    bool (*onlyMine)(const std::string& name) = nullptr;         // game thread
    std::string (*rowTitle)(const std::string& name) = nullptr;  // any thread
    bool (*rowStands)(std::span<const uint8_t> id) = nullptr;    // game thread
    Answer (*ask)(const std::string& name) = nullptr;            // game thread
};

// Once, at boot; every function is given.
void InstallServer(const ServerSource& source);

// On a host, the 32 bytes of the id under which this player's skin file `name` is given out to guests; empty when it is
// not given out, on a guest and with no session. Game thread.
std::string SharedId(const std::string& name);

// Whether nobody else can come to see this player's skin file `name`. False on a host until it has judged the file,
// and for a file the server does not share for what it is (an adult one). Game thread.
bool OnlyMine(const std::string& name);

// The title of the host's skin when a row of the server names it by `name` (the server's form, never the file one),
// filtered as a nickname is; empty otherwise. Any thread.
std::string RowTitle(const std::string& name);

// Whether the server gives out the skin file of this id now. Game thread.
bool RowStands(std::span<const uint8_t> id);

// Whether the body form `name` of the server's skin can be worn now, as Ask answers for this player's own: Making
// while it is downloaded or built, No when no row of the server names it, the player said no to it, or it cannot be
// made. Game thread.
Answer AskServer(const std::string& name);

// What moved of the server's skin: its row, its file landed, built, not to be had, or the row gone.
enum class ServerChange : uint8_t { Row, Landed, Made, Failed, Gone };
using ServerChangedFn = void (*)(ServerChange change);
void SubscribeServer(ServerChangedFn fn);    // once per function; game thread
void ServerSkinChanged(ServerChange change);  // game thread

}  // namespace coop::file_skins
