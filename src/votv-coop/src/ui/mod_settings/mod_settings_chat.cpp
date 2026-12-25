// ui/mod_settings/mod_settings_chat.cpp -- see mod_settings_chat.h.

#include "mod_settings_chat.h"

#include "coop/comms/chat_channels_file.h"
#include "coop/server_profile/chat_choice.h"
#include "coop/comms/chat_words.h"
#include "coop/text/utf8_codec.h"
#include "ui/chat/chat_editor.h"
#include "ui/mod_settings/mod_settings.h"   // DevChatWriteOff

#include <optional>
#include <utility>

namespace ui::mod_settings::detail::chat_setting {
namespace {

namespace CC = coop::chat_channels;
namespace CF = coop::chat_channels_file;
namespace CH = coop::chat_choice;
namespace CW = coop::chat_words;

std::optional<CC::Table> g_pending;   // the own table edited and not applied yet
Page g_page;
bool g_devWriteOff = false;

std::wstring Wide(const std::string& utf8) { return coop::text::FromUtf8Lossy(utf8.data(), utf8.size()); }

// The channels the choice of `preset` would give now: Your own shows the held table before the stored one.
CC::Table Shown(CC::Preset preset, const CF::Stored& stored) {
    if (preset == CC::Preset::Own && g_pending) return *g_pending;
    return CF::RowsFor({preset, stored.own});
}

}  // namespace

std::string Read() { return CF::WordOfPreset(CH::Read().preset); }

coop::config::SetResult Write(const std::string& token) {
    using coop::config::SetResult;
    CC::Preset preset;
    if (!CF::PresetOfWord(token, &preset)) return SetResult::Refused;
    // Another preset keeps the stored own table, unless the editor has finished one that is not written yet.
    CF::Stored stored = CH::Read();
    stored.preset = preset;
    if (g_pending) stored.own = *g_pending;
    else if (preset == CC::Preset::Own) stored.own = Shown(preset, stored);
    if (g_devWriteOff) return SetResult::Saved;
    return CH::Write(stored) ? SetResult::Saved : SetResult::Refused;
}

void Options(std::vector<Option>& out) {
    const CF::Stored stored = CH::Read();
    for (const CC::Preset preset : {CC::Preset::OneForEveryone, CC::Preset::NearbyAndEveryone, CC::Preset::RolePlay,
                                    CC::Preset::RussianAndEnglish, CC::Preset::Own}) {
        std::wstring about;
        for (const std::string& sentence : CW::Sentences(Shown(preset, stored))) about += L"\n" + Wide(sentence);
        out.push_back({CF::WordOfPreset(preset), Wide(CW::PresetName(preset)), std::move(about)});
    }
}

void Attach(const Page& page) { g_page = page; }

void SetUp() {
    if (!g_page.chosen || !g_page.done) return;
    const CF::Stored stored = CH::Read();
    CC::Preset preset = stored.preset;
    CF::PresetOfWord(g_page.chosen(), &preset);   // the page's choice, applied or not

    ui::chat_editor::Start start;
    start.table = Shown(preset, stored);
    start.onPreset = preset != CC::Preset::Own;
    start.own = g_pending ? g_pending : stored.own;
    start.done = g_page.done;
    ui::chat_editor::Open(start);
}

void Hold(const CC::Table& table) { g_pending = table; }

bool KeepsRefused(const Entry& e) { return e.write == &Write; }

bool Edited(const Entry& e) {
    if (e.write != &Write || !g_pending) return false;
    const CF::Stored stored = CH::Read();
    return !stored.own || !CC::SameRows(*g_pending, *stored.own);
}

void DropPending() {
    g_pending.reset();
    ui::chat_editor::Close("the page dropped its changes");   // an editor over a dropped page would hand it a stale edit
}

}  // namespace ui::mod_settings::detail::chat_setting

namespace ui::mod_settings {

void DevChatWriteOff(bool off) { detail::chat_setting::g_devWriteOff = off; }

}  // namespace ui::mod_settings
