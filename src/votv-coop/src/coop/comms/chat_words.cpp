// coop/comms/chat_words.cpp -- see coop/comms/chat_words.h.

#include "coop/comms/chat_words.h"

#include "coop/comms/chat_table.h"
#include "coop/comms/chat_tabs.h"
#include "coop/net/protocol.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"

namespace coop::chat_words {

using coop::chat_channels::Channel;
using coop::chat_channels::Preset;
using coop::chat_channels::Refusal;
using coop::chat_channels::Table;
using coop::chat_channels::Why;
using coop::chat_channels::Word;

std::string Name(const Channel& row) {
    switch (row.word) {
    case Word::Everyone:       return l10n::Tc("chat channel", "Everyone");
    case Word::Nearby:         return l10n::Tc("chat channel", "Nearby");
    case Word::OutOfCharacter: return l10n::Tc("chat channel", "Out of character");
    case Word::None:           break;
    }
    return row.name;
}

std::string Hearers(const Channel& row) { return Hearers(row, Name(row)); }

std::string Hearers(const Channel& row, const std::string& name) {
    if (row.word == Word::Everyone && row.metres == 0) return l10n::T("Everyone:");
    char text[256];
    if (row.metres != 0)
        l10n::Fmt(text, sizeof(text), l10n::T("%1$s, %2$d m:"), name.c_str(), static_cast<int>(row.metres));
    else
        l10n::Fmt(text, sizeof(text), l10n::T("%1$s, everyone:"), name.c_str());
    return text;
}

std::string Sentence(const Table& table, size_t row) {
    if (row >= table.rows.size()) return {};
    const Channel& c = table.rows[row];
    const int metres = static_cast<int>(c.metres);
    const char sign[] = {c.sign, '\0'};
    const std::string name = Name(c);
    char text[512];
    if (row == 0) {
        if (metres == 0) l10n::Fmt(text, sizeof(text), "%s", l10n::T("A plain line is heard by everyone."));
        else l10n::Fmt(text, sizeof(text), l10n::T("A plain line is heard by players within %d m."), metres);
    } else if (c.tab && c.sign != 0) {
        if (metres == 0)
            l10n::Fmt(text, sizeof(text),
                      l10n::T("The tab \"%1$s\", and a line that starts with %2$s, is heard by everyone."), name.c_str(), sign);
        else
            l10n::Fmt(text, sizeof(text),
                      l10n::T("The tab \"%1$s\", and a line that starts with %2$s, is heard by players within %3$d m."),
                      name.c_str(), sign, metres);
    } else if (c.tab) {
        if (metres == 0) l10n::Fmt(text, sizeof(text), l10n::T("The tab \"%1$s\" is heard by everyone."), name.c_str());
        else
            l10n::Fmt(text, sizeof(text), l10n::T("The tab \"%1$s\" is heard by players within %2$d m."), name.c_str(),
                      metres);
    } else {
        if (metres == 0) l10n::Fmt(text, sizeof(text), l10n::T("A line that starts with %1$s is heard by everyone."), sign);
        else
            l10n::Fmt(text, sizeof(text), l10n::T("A line that starts with %1$s is heard by players within %2$d m."), sign,
                      metres);
    }
    if (c.overhead) return text;
    char quiet[600];
    l10n::Fmt(quiet, sizeof(quiet), l10n::T("%s The words do not show over the head."), text);
    return quiet;
}

std::vector<std::string> Sentences(const Table& table) {
    std::vector<std::string> out;
    for (size_t i = 0; i < table.rows.size(); ++i) out.push_back(Sentence(table, i));
    return out;
}

const char* PresetName(Preset preset) {
    switch (preset) {
    case Preset::OneForEveryone:    return l10n::T("One for everyone");
    case Preset::NearbyAndEveryone: return l10n::T("Nearby, and everyone with !");
    case Preset::RolePlay:          return l10n::T("Role play");
    case Preset::RussianAndEnglish: return l10n::T("Russian and English");
    case Preset::Own:               break;
    }
    return l10n::T("Your own");
}

std::string RefusalText(const Refusal& refusal) {
    const char* words = nullptr;
    switch (refusal.why) {
    case Why::None:         return {};
    case Why::NoName:       words = l10n::T("Channel %d needs a name."); break;
    case Why::NameTwice:    words = l10n::T("Channel %d has the name of another channel."); break;
    case Why::SignTwice:    words = l10n::T("Channel %d has the sign of another channel."); break;
    case Why::Unwritable:   words = l10n::T("Channel %d needs a sign or a tab of its own, or nobody can write to it."); break;
    case Why::NameBadChar:  return l10n::T("A channel's name cannot have [ ] < > : / in it.");
    case Why::MetresTooFar: words = l10n::T("Channel %d: from 1 to 1000 m."); break;
    // The editor cuts and cleans a name and offers none of the others, so they share one sentence.
    case Why::NameTooLong:
    case Why::NameUnclean:
    case Why::WordAndName:
    case Why::BadSign:
    case Why::MainSign:
    case Why::MainTab:
    case Why::NoRows:
    case Why::TooManyRows:  words = l10n::T("Channel %d is not right."); break;
    }
    if (!words) return {};
    char text[256];
    l10n::Fmt(text, sizeof(text), words, refusal.row);
    return text;
}

std::string CutName(const std::string& name, const std::function<bool(const std::string&)>& fits) {
    if (fits(name)) return name;
    std::string start = name;
    while (!start.empty()) {
        start = coop::text::CapUtf8Bytes(start, start.size() - 1);   // one character less
        std::string cut = start + "...";
        if (fits(cut)) return cut;
    }
    return "...";
}

bool NeedsLabel(const Table& table) { return table.rows.size() != 1 || table.rows.front().metres != 0; }

std::string AnswerText(coop::net::ChatAnswerReason reason, uint16_t metres) {
    if (reason == coop::net::ChatAnswerReason::ChannelGone)
        return l10n::T("Not sent: the host changed the chat. Up arrow brings your line back.");
    char text[256];
    const auto table = coop::chat_table::Current();
    // In a channel's own tab a sign is sent as typed, so the way to everyone is told in the main tab alone.
    const coop::chat_tabs::Model& tabs = coop::chat_tabs::Now();
    const bool signsRead = tabs.Open() == tabs.Main();
    for (const Channel& row : table->rows) {
        if (!signsRead || row.sign == 0 || row.metres != 0) continue;
        const char sign[] = {row.sign, '\0'};
        l10n::Fmt(text, sizeof(text), l10n::T("You see nobody within %1$d m. To reach everyone, start with %2$s"),
                  static_cast<int>(metres), sign);
        return text;
    }
    l10n::Fmt(text, sizeof(text), l10n::T("You see nobody within %d m."), static_cast<int>(metres));
    return text;
}

const char* HostChangedText() { return l10n::T("The host changed the chat."); }
const char* LookAgainText() { return l10n::T("The host changed the chat. Look who will hear this."); }

}  // namespace coop::chat_words
