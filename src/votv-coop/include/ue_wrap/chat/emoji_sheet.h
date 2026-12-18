// ue_wrap/chat/emoji_sheet.h -- extracts the game's built-in email/chat emojis into a BGRA
// atlas using reflected UKismetRenderingLibrary + DataTable reads.
//
// Engine-wrapper layer (principle 7): no coop, network, or UI state.

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ue_wrap::chat_emoji {

// The game's emoji table: one row per shortcode, each carrying the FSlateBrush the game draws that emoji with (the extraction
// below reads it into an atlas, emoji_brush hands it out as it is).
inline constexpr const wchar_t* kEmojiTablePath = L"/Game/main/datatables/list_emailEmojis.list_emailEmojis";

struct Entry {
    std::string name;      // shortcode without colons, e.g. "alien"
    float u0 = 0.f, v0 = 0.f;
    float u1 = 1.f, v1 = 1.f;
};

struct Atlas {
    unsigned width = 0;
    unsigned height = 0;
    std::vector<uint8_t> bgra;
    std::vector<Entry> entries;
};

// Where the extraction stands. Idle: not loaded, and a load may be posted (once any backoff has passed).
// Loading: a load is posted or running on the game thread. Ready: the atlas is there, for good. Off:
// the load failed on every attempt and is not tried again this run.
enum class State : uint8_t { Idle, Loading, Ready, Off };

// Post a game-thread extraction when none is due or running. Safe from any thread, and cheap to call every
// frame: a load that failed waits out a backoff that doubles (2 s, 4 s, ...) and the fifth failure ends in
// Off with one log line. A world that is not up yet is not a failure and costs no attempt.
void RequestLoad();

// Any thread.
State GetState();

// Extractions that ran past the world check, failed or not. Any thread.
unsigned LoadAttempts();

// Extractions that produced the atlas: 1 once it is Ready, never more. Any thread.
unsigned LoadsDone();

// Thread-safe access to the extracted atlas (nullptr until ready).
std::shared_ptr<const Atlas> Snapshot();

// Dev (the chat_emoji_fail row): every extraction fails once it passes the world check, so the backoff
// and the Off state can be seen end to end. Any thread.
void SetForcedFailure(bool on);

}  // namespace ue_wrap::chat_emoji
