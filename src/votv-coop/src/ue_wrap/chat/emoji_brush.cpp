// ue_wrap/chat/emoji_brush.cpp -- see ue_wrap/chat/emoji_brush.h.

#include "ue_wrap/chat/emoji_brush.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/engine/data_table.h"
#include "ue_wrap/world/world_singleton.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <iterator>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ue_wrap::chat_emoji {
namespace {

namespace R = ue_wrap::reflection;

// The game's emoji table: one row per shortcode, each carrying the FSlateBrush the game draws that emoji with.
constexpr const wchar_t* kEmojiTablePath = L"/Game/main/datatables/list_emailEmojis.list_emailEmojis";
// The rows whose cell of the game's sheet (/Game/textures/ui/emojiSheet, the same in 0.9.0n and 0.10) has no visible pixel:
// the game draws nothing for them, so they are not indexed and their shortcode stays text.
constexpr std::string_view kNoPicture[] = {"alien", "corpse", "ghost", "skulls", "ufo"};
constexpr unsigned kMaxAttempts = 3;
constexpr ULONGLONG kRetryMs = 1000;   // between two attempts

GcPin g_table;                                       // the table, rooted: the rows below live in it
std::unordered_map<std::string, const uint8_t*> g_brushes;   // lower-cased shortcode -> its row's brush
std::vector<std::string> g_names;                    // the shortcodes as the table writes them, in its order
BrushState g_state = BrushState::Idle;
unsigned g_attempts = 0;
ULONGLONG g_notBefore = 0;
uint32_t g_revision = 0;

// The shortcode as lower-cased ASCII; empty for a name with another character (no such emoji exists, and none could be typed).
std::string KeyOf(const std::wstring& w) {
    std::string out;
    out.reserve(w.size());
    for (const wchar_t c : w) {
        if (c <= 0 || c >= 0x80) return {};
        out.push_back(static_cast<char>(c >= L'A' && c <= L'Z' ? c - L'A' + L'a' : c));
    }
    return out;
}

std::string KeyOf(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

// One attempt: the table loaded, pinned, and every row's brush indexed. True when the index holds a brush.
bool Load() {
    void* const table = ue_wrap::asset_load::LoadObjectByPath(kEmojiTablePath);
    void* const rowStruct = table ? ue_wrap::data_table::RowStruct(table) : nullptr;
    const int32_t brushOff = rowStruct ? R::FindPropertyOffset(rowStruct, L"Brush") : -1;
    std::vector<ue_wrap::data_table::RowRef> rows;
    if (brushOff < 0 || !ue_wrap::data_table::Rows(table, rows, "emoji_brush") || rows.empty()) return false;
    g_brushes.clear();
    g_names.clear();
    for (const auto& r : rows) {
        const std::wstring written = R::ToString(r.key);
        const std::string key = KeyOf(written);
        if (std::find(std::begin(kNoPicture), std::end(kNoPicture), key) != std::end(kNoPicture)) continue;
        if (key.empty() || !g_brushes.emplace(key, r.row + brushOff).second) continue;
        std::string name;
        name.reserve(written.size());
        for (const wchar_t c : written) name.push_back(static_cast<char>(c));   // ASCII, as KeyOf took it
        g_names.push_back(std::move(name));
    }
    if (g_brushes.empty() || !g_table.Pin(table)) {
        g_brushes.clear();
        g_names.clear();
        return false;
    }
    return true;
}

}  // namespace

BrushState BrushTable() {
    if (g_state != BrushState::Idle) return g_state;
    if (!ue_wrap::world_singleton::Gamemode()) return g_state;   // the world is not up: not an attempt
    const ULONGLONG now = ::GetTickCount64();
    if (now < g_notBefore) return g_state;
    if (Load()) {
        g_state = BrushState::Ready;
        ++g_revision;
        UE_LOGI("emoji_brush: %zu emoji brush(es) indexed from the game's table", g_brushes.size());
        return g_state;
    }
    ++g_attempts;
    g_notBefore = now + kRetryMs;
    if (g_attempts >= kMaxAttempts) {
        g_state = BrushState::Off;
        UE_LOGW("emoji_brush: OFF (the game's emoji table gave no brush in %u attempts); a shortcode stays text this run", g_attempts);
    }
    return g_state;
}

const void* BrushFor(std::string_view shortcode) {
    if (g_state != BrushState::Ready || shortcode.empty() || shortcode.size() > 32) return nullptr;
    const auto it = g_brushes.find(KeyOf(shortcode));
    return it == g_brushes.end() ? nullptr : it->second;
}

const std::vector<std::string>& Names() { return g_names; }

std::vector<std::string> Suggest(std::string_view prefix) {
    const std::string needle = KeyOf(prefix);
    std::vector<std::string> first;
    std::vector<std::string> rest;
    for (const std::string& name : g_names) {
        const std::string key = KeyOf(std::string_view(name));
        if (key.rfind(needle, 0) == 0) first.push_back(name);
        else if (!needle.empty() && key.find(needle) != std::string::npos) rest.push_back(name);
    }
    first.insert(first.end(), rest.begin(), rest.end());
    return first;
}

uint32_t BrushRevision() { return g_revision; }

}  // namespace ue_wrap::chat_emoji
