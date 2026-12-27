// coop/bug_report/report_redact.cpp -- see coop/bug_report/report_core.h. Apply scans a line left to right; at each position
// the first rule that matches wins, and every other byte is copied:
//   1. the marks (ue_wrap::log::Addr, Name, Text) -> addr#N(<class>), name#N (name#self for the reporter's own),
//      text#N, N in order of first appearance; an unclosed mark -> addr#?(open) and so on, the rest of the line dropped
//   2. GNS's own render of an IP identity, `ip:` + the address, which no site can mark
//   3. this machine's folders, the longest form that matches: local app data -> %LOCALAPPDATA%, the profile ->
//      %USERPROFILE%, the game's -> %GAME%, the player's chosen -> <your files>, <downloaded files>, each only at
//      a name's end; then any other `<sep>Users<sep>SEGMENT` -> user#N (Public, Default, Default User, All Users stay)
//   4. `gen:` + lowercase hex of 8 or more -> key#N, keyed by its first 8
//   5. a lowercase hex run of 32 (a player id), of 8 followed by `...` (a ShortId), or of 8 that
//      is the first 8 of an id the bundle holds -> player#N, keyed by the first 8
//   6. a join code, a backstop (nothing logs one): `ABCD-2345` anywhere, or the value of a code / codeTag key -> code#
//   7. a skin file: `file-` and 40 hex, its name, or 64 lowercase hex, its id -> skin#N, keyed by the first 40
// The reporter's own id and key print as player#self and key#self. The address token is
// addr#N(<class>), N counting distinct host parts (coop::net::endpoint_log::HostPart).

#include "coop/bug_report/report_core.h"

#include "coop/net/endpoint_log.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstdint>

namespace coop::bug_report {
namespace {

constexpr std::string_view kOpen = ue_wrap::log::kAddrOpen;
constexpr std::string_view kNameOpen = ue_wrap::log::kNameOpen;
constexpr std::string_view kTextOpen = ue_wrap::log::kTextOpen;
constexpr std::string_view kClose = ue_wrap::log::kAddrClose;
constexpr std::string_view kMarkBegin = kOpen.substr(0, 3);   // U+27E8, which all three open with
constexpr size_t kNone = std::string_view::npos;

bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsHex(char c) { return IsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
bool IsUpperHex(char c) { return c >= 'A' && c <= 'F'; }
bool IsWordChar(char c) {
    return IsDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}
bool IsSlash(char c) { return c == '\\' || c == '/'; }
bool IsAsciiLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
char Lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }
bool IsUpperOrDigit(char c) { return IsDigit(c) || (c >= 'A' && c <= 'Z'); }
bool IsAlnum(char c) { return IsDigit(c) || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// The hex digits of a skin file's name behind `file-` at `at`: 40 of them, in any case; kNone when it is no such name.
size_t SkinFileHexAt(std::string_view l, size_t at) {
    constexpr std::string_view kPrefix = "file-";
    if (l.size() - at < kPrefix.size() + 40 || (at > 0 && IsWordChar(l[at - 1]))) return kNone;
    for (size_t k = 0; k < kPrefix.size(); ++k)
        if (Lower(l[at + k]) != kPrefix[k]) return kNone;
    const size_t begin = at + kPrefix.size();
    size_t e = begin;
    while (e < l.size() && IsHex(l[e])) ++e;
    return e - begin == 40 ? begin : kNone;
}

// The dashed form of a join code at `at`: `ABCD-2345`, on word edges, 9 bytes.
bool DashedCodeAt(std::string_view l, size_t at) {
    if (at + 9 > l.size() || (at > 0 && IsWordChar(l[at - 1])) || (at + 9 < l.size() && IsWordChar(l[at + 9]))) return false;
    for (size_t k = 0; k < 9; ++k)
        if (k == 4 ? l[at + k] != '-' : !IsUpperOrDigit(l[at + k])) return false;
    return true;
}

// Where the value of a `code` or `codeTag` key begins when `at` is that key's first byte: after the optional Tag, any quotes,
// backslashes and spaces, one `:` or `=`, and any quotes, backslashes and spaces again. kNone when it is not such a key.
size_t CodeValueBegin(std::string_view l, size_t at) {
    if (l.substr(at, 4) != "code" || (at > 0 && IsWordChar(l[at - 1]))) return kNone;
    size_t p = at + 4;
    if (l.substr(p, 3) == "Tag") p += 3;
    const auto skip = [&] { while (p < l.size() && (l[p] == '"' || l[p] == '\\' || l[p] == ' ')) ++p; };
    skip();
    if (p >= l.size() || (l[p] != ':' && l[p] != '=')) return kNone;
    ++p;
    skip();
    return p;
}

// A byte after a folder form that does not continue a folder's name: a line's end, one of
// `\ / ' " ) ] , ; : space tab CR`, or a `.` that ends a sentence (then the end, a space or CR).
bool FolderBoundary(std::string_view line, size_t pos) {
    if (pos >= line.size()) return true;
    switch (line[pos]) {
        case '\\': case '/': case '\'': case '"': case ')': case ']': case ',': case ';':
        case ':': case ' ': case '\t': case '\r':
            return true;
        case '.': {
            const size_t next = pos + 1;
            return next >= line.size() || line[next] == ' ' || line[next] == '\r';
        }
        default:
            return false;
    }
}

// `a.b.c.d`, each 1-3 decimal digits and at most 255.
bool ParseV4(std::string_view h, int (&oct)[4]) {
    size_t p = 0;
    for (int k = 0; k < 4; ++k) {
        size_t d = p;
        int v = 0;
        while (d < h.size() && IsDigit(h[d]) && d - p < 3) v = v * 10 + (h[d++] - '0');
        if (d == p || v > 255) return false;
        oct[k] = v;
        p = d;
        if (k < 3) {
            if (p >= h.size() || h[p] != '.') return false;
            ++p;
        }
    }
    return p == h.size();
}

bool StartsWith(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

// The class of a host part, already lower-cased.
const char* ClassOf(std::string_view h) {
    if (h.empty()) return "empty";
    int o[4];
    if (ParseV4(h, o)) {
        if (o[0] == 127) return "v4,loopback";
        if (o[0] == 10 || (o[0] == 172 && o[1] >= 16 && o[1] <= 31) ||
            (o[0] == 192 && o[1] == 168) || (o[0] == 169 && o[1] == 254))
            return "v4,lan";
        return "v4,public";
    }
    size_t colons = 0;
    bool v6Bytes = true, nameBytes = true;
    for (const char c : h) {
        if (c == ':') ++colons;
        if (!IsHex(c) && c != ':' && c != '.') v6Bytes = false;
        if (!IsDigit(c) && !IsAsciiLetter(c) && c != '-' && c != '.') nameBytes = false;
    }
    if (colons >= 2 && v6Bytes) {
        if (h == "::1") return "v6,loopback";
        if (StartsWith(h, "fc") || StartsWith(h, "fd") || StartsWith(h, "fe80")) return "v6,lan";
        return "v6,public";
    }
    return nameBytes ? "name" : "unparsed";
}

// After a `:` and at least one digit, the port; else `e` itself.
size_t SkipPort(std::string_view l, size_t e) {
    if (e + 1 < l.size() && l[e] == ':' && IsDigit(l[e + 1])) {
        ++e;
        while (e < l.size() && IsDigit(l[e])) ++e;
    }
    return e;
}

// Where the address GNS printed after `ip:` ends, or kNone when what follows is none of the three
// shapes: a dotted quad with an optional `:port`, a `[v6]` with an optional `:port`, a bare v6.
size_t GnsValueEnd(std::string_view l, size_t b) {
    const size_t n = l.size();
    if (b >= n) return kNone;
    if (l[b] == '[') {
        const size_t close = l.find(']', b);
        return close == kNone ? kNone : SkipPort(l, close + 1);
    }
    size_t p = b;
    bool quad = true;
    for (int k = 0; k < 4 && quad; ++k) {
        size_t d = p;
        while (d < n && IsDigit(l[d]) && d - p < 3) ++d;
        if (d == p || (d < n && IsDigit(l[d]))) { quad = false; break; }
        p = d;
        if (k < 3) {
            if (p < n && l[p] == '.') ++p;
            else quad = false;
        }
    }
    if (quad) return SkipPort(l, p);
    size_t d = b;
    size_t colons = 0;
    while (d < n && (IsHex(l[d]) || l[d] == ':' || l[d] == '.')) {
        if (l[d] == ':') ++colons;
        ++d;
    }
    return colons >= 2 ? d : kNone;
}

// True when a slash comes before the next quote or the line's end: the path goes on there.
bool SlashBeforeQuote(std::string_view l, size_t from) {
    for (size_t k = from; k < l.size(); ++k) {
        const char c = l[k];
        if (c == '"' || c == '\'' || c == '\r' || c == '\n') return false;
        if (IsSlash(c)) return true;
    }
    return false;
}

// A byte, other than the slashes, that Windows forbids in a file name.
bool IsForbiddenInName(char c) {
    return c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|';
}

// Whether the quote at `at`, in a path a quote opened, closes it: no letter, digit or non-ASCII character
// follows, and no slash does before the next quote, forbidden byte or mark. An apostrophe before a space
// in a path that ends at this folder (`'C:\Users\O' Brien'`) reads as the close.
bool QuoteCloses(std::string_view l, size_t at) {
    for (size_t k = at + 1; k < l.size(); ++k) {
        const char c = l[k];
        if (c == '\'' || c == '\r' || c == '\n' || IsForbiddenInName(c) || StartsWith(l.substr(k), kMarkBegin)) return true;
        if (IsSlash(c)) return false;
        if (k == at + 1 && (IsAsciiLetter(c) || IsDigit(c) || static_cast<unsigned char>(c) >= 0x80)) return false;
    }
    return true;
}

// `<sep>Users<sep>SEGMENT` with `at` on the first slash of the first separator, a separator being any run
// of slashes of either kind (a path escaped twice has four) and "Users" in any ASCII case. The segment
// ends at a slash, at a byte Windows forbids in a file name, at a control byte, at a mark (whose value has
// its own rule), at the line's end, at a single quote only when that quote opened the path and this one
// closes it (`'C:\Users\O'Neil'` is a name with a quote in it), and at `)`, `]`, `,` or `;` that a space or
// the line's end follows when no slash follows it before the next quote. Windows allows none of those four
// but `)` in an account's name, so a folder that ends its line there is cut at that byte. False when the
// text there is no such path.
bool UsersSegment(std::string_view l, size_t at, size_t& begin, size_t& end) {
    const size_t n = l.size();
    if (at >= n || !IsSlash(l[at]) || (at > 0 && IsSlash(l[at - 1]))) return false;
    const auto skipSeparator = [&](size_t p) {
        size_t q = p;
        while (q < n && IsSlash(l[q])) ++q;
        return q;
    };
    size_t p = skipSeparator(at);
    if (p + 5 > n) return false;
    for (size_t k = 0; k < 5; ++k)
        if (Lower(l[p + k]) != "users"[k]) return false;
    p += 5;
    const size_t segBegin = skipSeparator(p);
    if (segBegin == p) return false;
    const bool drive = at >= 2 && l[at - 1] == ':' && IsAsciiLetter(l[at - 2]);
    const size_t pathStart = drive ? at - 2 : at;
    const bool quoteOpened = pathStart > 0 && l[pathStart - 1] == '\'';
    size_t e = segBegin;
    while (e < n) {
        const unsigned char c = static_cast<unsigned char>(l[e]);
        if (IsSlash(l[e]) || c < 0x20 || StartsWith(l.substr(e), kMarkBegin) || StartsWith(l.substr(e), kClose)) break;
        if (quoteOpened && c == '\'' && QuoteCloses(l, e)) break;
        if (IsForbiddenInName(l[e])) break;
        if ((c == ')' || c == ']' || c == ',' || c == ';') && (e + 1 == n || l[e + 1] == ' ') &&
            !SlashBeforeQuote(l, e + 1))
            break;
        ++e;
    }
    if (e == segBegin) return false;
    begin = segBegin;
    end = e;
    return true;
}

// The folders of a Windows install that belong to no one.
bool IsSharedUserFolder(std::string_view segment) {
    std::string low(segment);
    for (char& c : low) c = Lower(c);
    return low == "public" || low == "default" || low == "default user" || low == "all users";
}

// The text a mark holds as the redactor compares it: the value the mark function writes.
std::string MarkedValue(std::string_view mark) {
    return std::string(mark.substr(kNameOpen.size(), mark.size() - kNameOpen.size() - kClose.size()));
}

}  // namespace

Redactor::Redactor(RedactContext ctx) {
    pathNameTextOff_ = ctx.nameTextPathRulesOff;
    const auto add = [this](const std::vector<std::string>& forms, const char* token) {
        std::vector<std::string> kept;
        for (const std::string& f : forms)
            if (!f.empty() && std::find(kept.begin(), kept.end(), f) == kept.end()) kept.push_back(f);
        std::stable_sort(kept.begin(), kept.end(),
                         [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
        for (std::string& f : kept) folders_.push_back({std::move(f), token});
    };
    if (!pathNameTextOff_) {
        add(ctx.localAppDataForms, "%LOCALAPPDATA%");
        add(ctx.profileForms, "%USERPROFILE%");
        add(ctx.gameForms, "%GAME%");
        add(ctx.yourForms, "<your files>");
        add(ctx.downloadedForms, "<downloaded files>");
        startsRule_[static_cast<unsigned char>('\\')] = true;  // the \Users\ rule's first byte
        startsRule_[static_cast<unsigned char>('/')] = true;
    }
    for (const std::string& n : ctx.selfNames)
        if (!n.empty()) selfNames_.insert(MarkedValue(ue_wrap::log::Name(n)));
    if (ctx.selfPlayerId.size() == 32) selfPlayer8_ = ctx.selfPlayerId.substr(0, 8);
    if (ctx.selfKey.size() >= 12 && StartsWith(ctx.selfKey, "gen:")) selfKey8_ = ctx.selfKey.substr(4, 8);

    startsRule_[0xE2] = true;  // the marks' first byte
    startsRule_[static_cast<unsigned char>('i')] = true;
    startsRule_[static_cast<unsigned char>('g')] = true;
    for (int c = 0; c < 256; ++c)
        if (IsHex(static_cast<char>(c))) startsRule_[static_cast<size_t>(c)] = true;
    for (char c = 'G'; c <= 'Z'; ++c) startsRule_[static_cast<unsigned char>(c)] = true;   // the dashed code's letters ('c' is hex)
    for (const Folder& f : folders_) {
        const char c = f.bytes[0];
        startsRule_[static_cast<unsigned char>(c)] = true;
        if (IsAsciiLetter(c)) {
            startsRule_[static_cast<unsigned char>(Lower(c))] = true;
            startsRule_[static_cast<unsigned char>(c >= 'a' ? c - 'a' + 'A' : c)] = true;
        }
        if (IsSlash(c)) {
            startsRule_[static_cast<unsigned char>('\\')] = true;
            startsRule_[static_cast<unsigned char>('/')] = true;
        }
    }
}

// A form matches `\` and `/` for each other, ASCII letters in either case, other bytes exactly,
// and only at a name's end.
bool Redactor::MatchFolder(std::string_view line, size_t at, const Folder& f) const {
    const std::string& form = f.bytes;
    if (at + form.size() > line.size()) return false;
    for (size_t k = 0; k < form.size(); ++k) {
        const char a = line[at + k], b = form[k];
        if (a == b) continue;
        if (IsSlash(a) && IsSlash(b)) continue;
        if (IsAsciiLetter(a) && IsAsciiLetter(b) && Lower(a) == Lower(b)) continue;
        return false;
    }
    return FolderBoundary(line, at + form.size());
}

std::string Redactor::AddressToken(std::string_view value) {
    std::string host = coop::net::endpoint_log::HostPart(value);
    for (char& c : host) c = Lower(c);
    const auto it = addresses_.emplace(host, static_cast<int>(addresses_.size()) + 1).first;
    return "addr#" + std::to_string(it->second) + "(" + ClassOf(host) + ")";
}

std::string Redactor::PlayerToken(std::string_view first8) {
    if (!selfPlayer8_.empty() && first8 == selfPlayer8_) return "player#self";
    const auto it = players_.emplace(std::string(first8), static_cast<int>(players_.size()) + 1).first;
    return "player#" + std::to_string(it->second);
}

std::string Redactor::KeyToken(std::string_view first8) {
    if (!selfKey8_.empty() && first8 == selfKey8_) return "key#self";
    const auto it = keys_.emplace(std::string(first8), static_cast<int>(keys_.size()) + 1).first;
    return "key#" + std::to_string(it->second);
}

// A name or a text counts in the order its value first appears, which is the order of the zip's
// entries and of the lines in each; never a sort, a hash or a length, which would tell a reader
// something about the name.
std::string Redactor::NameToken(std::string_view value) {
    if (selfNames_.count(std::string(value)) != 0) return "name#self";
    const auto it = names_.emplace(std::string(value), static_cast<int>(names_.size()) + 1).first;
    return "name#" + std::to_string(it->second);
}

std::string Redactor::TextToken(std::string_view value) {
    const auto it = texts_.emplace(std::string(value), static_cast<int>(texts_.size()) + 1).first;
    return "text#" + std::to_string(it->second);
}

std::string Redactor::SkinToken(std::string_view hex40) {
    std::string key(hex40);
    for (char& c : key) c = Lower(c);
    const auto it = skins_.emplace(std::move(key), static_cast<int>(skins_.size()) + 1).first;
    return "skin#" + std::to_string(it->second);
}

std::string Redactor::UserToken(std::string_view segment) {
    std::string key(segment);
    for (char& c : key) c = Lower(c);
    const auto it = users_.emplace(key, static_cast<int>(users_.size()) + 1).first;
    return "user#" + std::to_string(it->second);
}

bool Redactor::ApplyMark(std::string_view line, size_t& at, std::string& out) {
    enum class Kind { Addr, Name, Text } kind;
    if (line.substr(at, kOpen.size()) == kOpen) kind = Kind::Addr;
    else if (line.substr(at, kNameOpen.size()) == kNameOpen) kind = Kind::Name;
    else if (line.substr(at, kTextOpen.size()) == kTextOpen) kind = Kind::Text;
    else return false;
    const size_t valueBegin = at + kOpen.size();  // the three opens are one length
    const size_t close = line.find(kClose, valueBegin);
    const bool keep = kind != Kind::Addr && pathNameTextOff_;
    if (keep) {
        // The control zip: the value stays, the mark goes.
        out.append(line.substr(valueBegin, close == kNone ? kNone : close - valueBegin));
        at = close == kNone ? line.size() : close + kClose.size();
        return true;
    }
    unsigned& count = kind == Kind::Addr ? counts_.addresses : kind == Kind::Name ? counts_.names : counts_.texts;
    ++count;
    if (close == kNone) {
        out += kind == Kind::Addr ? "addr#?(open)" : kind == Kind::Name ? "name#?(open)" : "text#?(open)";
        at = line.size();
        return true;
    }
    const std::string_view value = line.substr(valueBegin, close - valueBegin);
    out += kind == Kind::Addr ? AddressToken(value) : kind == Kind::Name ? NameToken(value) : TextToken(value);
    at = close + kClose.size();
    return true;
}

bool Redactor::ApplyUsersPath(std::string_view line, size_t& at, std::string& out) {
    size_t begin = 0, end = 0;
    if (!UsersSegment(line, at, begin, end) || IsSharedUserFolder(line.substr(begin, end - begin))) return false;
    out.append(line.data() + at, begin - at);
    out += UserToken(line.substr(begin, end - begin));
    ++counts_.users;
    at = end;
    return true;
}

void Redactor::Learn(std::string_view line) {
    const size_t n = line.size();
    size_t i = 0;
    while (i < n) {
        if (!IsHex(line[i])) { ++i; continue; }
        size_t e = i;
        bool lower = true;
        while (e < n && IsHex(line[e])) {
            if (IsUpperHex(line[e])) lower = false;
            ++e;
        }
        if (e - i == 32 && lower) learned8_.emplace(line.substr(i, 8));
        i = e;
    }
}

std::string Redactor::Apply(std::string_view line) {
    std::string out;
    out.reserve(line.size());
    const size_t n = line.size();
    size_t i = 0;
    while (i < n) {
        size_t j = i;
        while (j < n && !startsRule_[static_cast<unsigned char>(line[j])]) ++j;
        out.append(line.data() + i, j - i);
        i = j;
        if (i >= n) break;
        const char c = line[i];

        if (static_cast<unsigned char>(c) == 0xE2 && ApplyMark(line, i, out)) continue;
        if (c == 'i' && line.substr(i, 3) == "ip:" && (i == 0 || !IsWordChar(line[i - 1]))) {
            const size_t valueBegin = i + 3;
            const size_t valueEnd = GnsValueEnd(line, valueBegin);
            if (valueEnd != kNone) {
                ++counts_.addresses;
                out += AddressToken(line.substr(valueBegin, valueEnd - valueBegin));
                i = valueEnd;
                continue;
            }
        }
        // The longest form that matches: the game's folder may sit inside the profile's, and its form says more.
        const Folder* folder = nullptr;
        for (const Folder& f : folders_)
            if ((!folder || f.bytes.size() > folder->bytes.size()) && MatchFolder(line, i, f)) folder = &f;
        if (folder) {
            out += folder->token;
            ++counts_.profile;
            i += folder->bytes.size();
            continue;
        }
        if (!pathNameTextOff_ && IsSlash(c) && ApplyUsersPath(line, i, out)) continue;
        if (c == 'g' && line.substr(i, 4) == "gen:" && (i == 0 || !IsWordChar(line[i - 1]))) {
            const size_t hexBegin = i + 4;
            size_t e = hexBegin;
            while (e < n && IsHex(line[e]) && !IsUpperHex(line[e])) ++e;
            if (e - hexBegin >= 8) {
                out += KeyToken(line.substr(hexBegin, 8));
                ++counts_.keys;
                i = e;
                continue;
            }
        }
        if (Lower(c) == 'f') {
            const size_t hexBegin = SkinFileHexAt(line, i);
            if (hexBegin != kNone) {
                out += SkinToken(line.substr(hexBegin, 40));
                ++counts_.skins;
                i = hexBegin + 40;
                continue;
            }
        }
        if (c == 'c') {
            const size_t valueBegin = CodeValueBegin(line, i);
            if (valueBegin != kNone) {
                size_t e = valueBegin;
                while (e < n && IsAlnum(line[e])) ++e;
                if (e - valueBegin >= 8) {
                    out.append(line.data() + i, valueBegin - i);
                    out += "code#";
                    ++counts_.codes;
                    i = e;
                    continue;
                }
            }
        }
        if (IsUpperOrDigit(c) && DashedCodeAt(line, i)) {
            out += "code#";
            ++counts_.codes;
            i += 9;
            continue;
        }
        if (IsHex(c) && (i == 0 || !IsHex(line[i - 1]))) {
            size_t e = i;
            bool lower = true;
            while (e < n && IsHex(line[e])) {
                if (IsUpperHex(line[e])) lower = false;
                ++e;
            }
            const size_t len = e - i;
            if (lower && len == 64) {
                out += SkinToken(line.substr(i, 40));
                ++counts_.skins;
                i = e;
                continue;
            }
            if (lower && (len == 32 || len == 8)) {
                const std::string_view first8 = line.substr(i, 8);
                const bool shortId = len == 8 && line.substr(e, 3) == "...";
                if (len == 32 || shortId || (!selfPlayer8_.empty() && first8 == selfPlayer8_) ||
                    learned8_.count(std::string(first8)) != 0) {
                    out += PlayerToken(first8);
                    ++counts_.players;
                    i = e;
                    continue;
                }
            }
        }
        out.push_back(c);
        ++i;
    }
    return out;
}

}  // namespace coop::bug_report
