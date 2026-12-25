// coop/comms/chat_channels_file.cpp -- see coop/comms/chat_channels_file.h.

#include "coop/comms/chat_channels_file.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/moderation/record_file.h"
#include "coop/session/host_state.h"  // host_notice::Say
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <nlohmann/json.hpp>

#include <filesystem>
#include <system_error>

namespace fs = std::filesystem;

namespace coop::chat_channels_file {

using coop::chat_channels::Channel;
using coop::chat_channels::Preset;
using coop::chat_channels::Table;
using coop::chat_channels::Word;

namespace {

using Json = nlohmann::json;

constexpr const wchar_t* kFileName = L"chat.json";
constexpr long long kVersion = 1;

struct PresetWord { Preset preset; const char* word; };
constexpr PresetWord kPresets[] = {
    {Preset::OneForEveryone, "everyone"}, {Preset::NearbyAndEveryone, "nearby"}, {Preset::RolePlay, "roleplay"},
    {Preset::RussianAndEnglish, "languages"}, {Preset::Own, "own"},
};

struct ChannelWord { Word word; const char* text; };
constexpr ChannelWord kWords[] = {
    {Word::Everyone, "everyone"}, {Word::Nearby, "nearby"}, {Word::OutOfCharacter, "outofcharacter"},
};

// One row of `own`. False with `why` set when a field is missing, of the wrong kind or out of its type's range;
// what the row then means is Check's to judge.
bool ParseRow(const Json& rec, Channel* c, const char** why) {
    auto bad = [&](const char* what) { *why = what; return false; };
    if (!rec.is_object()) return bad("the channel is not an object");

    const auto word = rec.find("word");
    const auto name = rec.find("name");
    if (word != rec.end() && name != rec.end()) return bad("the channel has a word and a name");
    if (word != rec.end()) {
        if (!word->is_string()) return bad("its word is not a text");
        for (const ChannelWord& w : kWords)
            if (word->get_ref<const std::string&>() == w.text) c->word = w.word;
        if (c->word == Word::None) return bad("its word is none this build knows");
    }
    if (name != rec.end()) {
        if (!name->is_string()) return bad("its name is not a text");
        c->name = name->get<std::string>();
    }

    const auto hears = rec.find("hears");
    if (hears == rec.end()) return bad("it does not say who hears it");
    if (!(hears->is_string() && hears->get_ref<const std::string&>() == "all")) {
        const long long metres = hears->is_number_integer() ? hears->get<long long>() : 0;
        if (metres < 1 || metres > UINT16_MAX) return bad("who hears is neither \"all\" nor a number of metres");
        c->metres = static_cast<uint16_t>(metres);
    }

    const auto sign = rec.find("sign");
    if (sign != rec.end()) {
        if (!sign->is_string()) return bad("its sign is not a text");
        const std::string& s = sign->get_ref<const std::string&>();
        if (s.size() != 1 || s[0] == '\0') return bad("its sign is not one character");
        c->sign = s[0];
    }

    const auto tab = rec.find("tab");
    const auto overhead = rec.find("overhead");
    if (tab == rec.end() || !tab->is_boolean()) return bad("tab is neither true nor false");
    if (overhead == rec.end() || !overhead->is_boolean()) return bad("overhead is neither true nor false");
    c->tab = tab->get<bool>();
    c->overhead = overhead->get<bool>();
    return true;
}

// False with `why` and, for a fault of one channel, `row` set.
bool Parse(const std::string& text, Stored* out, int* row, std::string* why) {
    auto bad = [&](const char* what) { *why = what; return false; };
    const Json root = Json::parse(text.begin(), text.end(), nullptr, false);
    if (root.is_discarded() || !root.is_object()) return bad("it is not a JSON object");
    const auto version = root.find("version");
    if (version == root.end() || !version->is_number_integer() || version->get<long long>() != kVersion)
        return bad("its version is not one this build knows");

    const auto preset = root.find("preset");
    if (preset == root.end() || !preset->is_string()) return bad("it names no preset");
    if (!PresetOfWord(preset->get_ref<const std::string&>(), &out->preset))
        return bad("its preset is none this build knows");

    const auto own = root.find("own");
    if (own == root.end()) {
        if (out->preset == Preset::Own) return bad("it asks for the host's own table and holds none");
        return true;
    }
    if (!own->is_array()) return bad("own is not a list");
    Table table;
    int n = 0;
    for (const Json& rec : *own) {
        ++n;
        Channel c;
        const char* fault = "";
        if (!ParseRow(rec, &c, &fault)) {
            *row = n;
            return bad(fault);
        }
        table.rows.push_back(std::move(c));
    }
    const coop::chat_channels::Refusal refusal = coop::chat_channels::Check(table);
    if (!refusal.ok()) {
        *row = refusal.row;
        return bad(coop::chat_channels::Describe(refusal.why));
    }
    out->own = std::move(table);
    return true;
}

std::string Serialize(const Stored& stored) {
    using Ordered = nlohmann::ordered_json;
    Ordered root = Ordered::object();
    root["version"] = kVersion;
    root["preset"] = WordOfPreset(stored.preset);
    if (stored.own) {
        Ordered rows = Ordered::array();
        for (const Channel& c : stored.own->rows) {
            Ordered rec = Ordered::object();
            for (const ChannelWord& w : kWords)
                if (w.word == c.word) rec["word"] = w.text;
            if (c.word == Word::None) rec["name"] = c.name;
            if (c.metres == 0) rec["hears"] = "all";
            else rec["hears"] = c.metres;
            if (c.sign != 0) rec["sign"] = std::string(1, c.sign);
            rec["tab"] = c.tab;
            rec["overhead"] = c.overhead;
            rows.push_back(std::move(rec));
        }
        root["own"] = std::move(rows);
    }
    return root.dump(2, ' ', false, Ordered::error_handler_t::replace);
}

}  // namespace

const char* WordOfPreset(Preset preset) {
    for (const PresetWord& p : kPresets)
        if (p.preset == preset) return p.word;
    return "everyone";
}

bool PresetOfWord(std::string_view word, Preset* out) {
    for (const PresetWord& p : kPresets) {
        if (word != p.word) continue;
        *out = p.preset;
        return true;
    }
    return false;
}

Table RowsFor(const Stored& stored) {
    if (stored.preset != Preset::Own) return coop::chat_channels::RowsOf(stored.preset);
    return stored.own ? *stored.own : coop::chat_channels::RowsOf(Preset::OneForEveryone);
}

ReadResult Read(const std::wstring& serverDir) {
    ReadResult result;
    if (serverDir.empty()) return result;
    const fs::path path = fs::path(serverDir) / kFileName;
    auto refuse = [&](const char* why) {
        result.outcome = Outcome::Refused;
        result.why = why;
        return result;
    };
    // The size is asked first: the reader below takes a file whole, whatever its length.
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(path, ec);
    if (!ec && size > kMaxBytes) return refuse("it is over 64 KiB");
    const coop::record_file::WholeFile file = coop::record_file::ReadWhole(path);
    if (file.state == coop::record_file::FileState::Absent) return result;
    if (file.state == coop::record_file::FileState::Unreadable) return refuse("it could not be read");

    Stored stored;
    if (!Parse(file.text, &stored, &result.row, &result.why)) {
        result.outcome = Outcome::Refused;
        return result;
    }
    result.outcome = Outcome::Loaded;
    result.stored = std::move(stored);
    return result;
}

bool Write(const std::wstring& serverDir, const Stored& stored) {
    if (serverDir.empty()) return false;
    const fs::path path = fs::path(serverDir) / kFileName;
    const atomic_file::Result r =
        atomic_file::Write(path, Serialize(stored), atomic_file::Mode::Replace, atomic_file::Sync::ToDisk);
    if (!r.ok())
        UE_LOGE("chat_channels: could not write %s (%s)", ue_wrap::log::Text(path.wstring()).c_str(),
                atomic_file::Describe(r).c_str());
    return r.ok();
}

void KeepRefused(const std::wstring& serverDir) {
    if (Read(serverDir).outcome != Outcome::Refused) return;
    const fs::path path = fs::path(serverDir) / kFileName;
    fs::path kept = path;
    kept += L".refused";
    std::error_code ec;
    fs::copy_file(path, kept, fs::copy_options::overwrite_existing, ec);
    if (ec)
        UE_LOGW("chat_channels: %s could not be kept as chat.json.refused before it is written over (error %d)",
                ue_wrap::log::Text(path.wstring()).c_str(), ec.value());
    else
        UE_LOGI("chat_channels: %s was refused and is kept as chat.json.refused before it is written over",
                ue_wrap::log::Text(path.wstring()).c_str());
}

Table LoadAtHostStart(const std::wstring& serverDir) {
    const ReadResult read = Read(serverDir);
    // A missing or refused file leaves `stored` at its default, one channel for everyone.
    Table table = RowsFor(read.stored);
    if (read.outcome == Outcome::Missing) return table;
    const std::wstring path = (fs::path(serverDir) / kFileName).wstring();
    if (read.outcome == Outcome::Loaded) {
        UE_LOGI("chat_channels: %s read -- preset %s, %zu channel(s) of the host's own",
                ue_wrap::log::Text(path).c_str(), WordOfPreset(read.stored.preset),
                read.stored.own ? read.stored.own->rows.size() : size_t{0});
        return table;
    }
    UE_LOGW("chat_channels: %s refused at row %d: %s -- everyone hears everyone, and the file is left as it is",
            ue_wrap::log::Text(path).c_str(), read.row, read.why.c_str());
    char text[512];
    if (read.row > 0)
        l10n::Fmt(text, sizeof(text), l10n::T("The chat's file could not be read, so everyone hears everyone. The "
                                              "file is untouched: chat.json, row %d."), read.row);
    else
        l10n::Fmt(text, sizeof(text), l10n::T("The chat's file could not be read, so everyone hears everyone. The "
                                              "file is untouched: chat.json."));
    // Said as information: the file does not stop hosting.
    coop::host_notice::Say(text);
    return table;
}

}  // namespace coop::chat_channels_file
