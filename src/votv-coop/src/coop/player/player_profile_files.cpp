// coop/player/player_profile_files.cpp -- see player_profile_files.h.

#include "player_profile_files.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/net/blob_chunks.h"  // Fnv64, the file's integrity hash
#include "coop/player/player_profile_types.h"  // kPaidAwardsId, the save record's id
#include "coop/session/player_handshake.h"  // IsValidGuid
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <fstream>
#include <iterator>
#include <string_view>
#include <system_error>
#include <utility>

namespace coop::player_profile_store::files {
namespace {

namespace fs = std::filesystem;

// The names of a kept original: <guid>.v3.json, and for a later, different profile <guid>.v3-<8 hex>.json.
constexpr std::wstring_view kKeptSuffix = L".v3.json";
constexpr std::wstring_view kKeptHashMark = L".v3-";

// Whether `name` is <32 hex> followed by `suffix`.
bool IsGuidNamed(const std::wstring& name, std::wstring_view suffix) {
    if (name.size() != 32 + suffix.size() || std::wstring_view(name).substr(32) != suffix) return false;
    std::string guid;
    for (size_t i = 0; i < 32; ++i) {
        if (name[i] > 0x7F) return false;
        guid.push_back(static_cast<char>(name[i]));
    }
    return coop::player_handshake::IsValidGuid(guid);
}

// Is this one of the set's files: a profile, a kept original or the save's record?
bool IsSetFile(const fs::path& file) { return IsProfile(file) || IsKeptOriginal(file) || IsSaveRecord(file); }

// The name of `file` without the .bak it may end in.
std::wstring WithoutBak(const fs::path& file) {
    std::wstring name = file.filename().wstring();
    if (name.size() > 4 && name.compare(name.size() - 4, 4, L".bak") == 0) name.resize(name.size() - 4);
    return name;
}

// The files that go with a set: its own, and the unreadable ones set aside.
bool Travels(const fs::path& file) { return IsSetFile(file) || IsUnreadAside(file); }

std::string Hex(const std::vector<uint8_t>& b) {
    static const char k[] = "0123456789abcdef";
    std::string s;
    s.reserve(b.size() * 2);
    for (uint8_t c : b) { s.push_back(k[c >> 4]); s.push_back(k[c & 0xF]); }
    return s;
}

// Decode a hex string of either case to bytes. False on an odd length or a non-hex digit.
bool UnHex(const std::string& s, std::vector<uint8_t>& out) {
    if (s.size() & 1) return false;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    out.clear();
    out.reserve(s.size() / 2);
    for (size_t i = 0; i < s.size(); i += 2) {
        const int hi = nib(s[i]), lo = nib(s[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    return true;
}

// Extract the value of a string field from our flat JSON (no nesting or escapes are used).
bool JsonStr(const std::string& doc, const char* key, std::string& out) {
    std::string needle = std::string("\"") + key + "\":\"";
    const size_t k = doc.find(needle);
    if (k == std::string::npos) return false;
    const size_t v = k + needle.size();
    const size_t e = doc.find('"', v);
    if (e == std::string::npos) return false;
    out = doc.substr(v, e - v);
    return true;
}

// Writes `text`, a profile file holding `blob`, as `kept`, never over a file that is there. Already: the file there holds
// that blob. Other: it holds another, or does not read. Failed: the write failed. `why` says the last two.
Keep KeepAs(const fs::path& kept, const std::string& text, const std::vector<uint8_t>& blob, std::string& why) {
    const atomic_file::Result r =
        atomic_file::Write(kept, text, atomic_file::Mode::CreateOnly, atomic_file::Sync::ToDisk);
    if (r.ok()) return Keep::Written;
    if (!atomic_file::TargetExisted(r)) {
        why = atomic_file::Describe(r);
        return Keep::Failed;
    }
    std::vector<uint8_t> there;
    if (ParseBlobFile(kept, there) && there == blob) return Keep::Already;
    why = "its name holds another profile, or a file that does not read";
    return Keep::Other;
}

// Moves a file that did not read to <name>.unread-<seconds>, a name nothing has: its bytes stay for a person to rescue,
// and the profile is written beside them, never over them.
bool SetUnread(const fs::path& file, std::string& why) {
    long long stamp = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    for (int tries = 0; tries < 100; ++tries, ++stamp) {
        const fs::path aside = fs::path(file).concat(L".unread-" + std::to_wstring(stamp));
        if (::MoveFileExW(file.c_str(), aside.c_str(), 0)) {  // no replace: a name in use is left alone
            UE_LOGW("player_profile: '%s' did not read -- kept as '%s', a new one is written",
                    ue_wrap::log::Text(file.wstring()).c_str(), ue_wrap::log::Text(aside.wstring()).c_str());
            return true;
        }
        const DWORD e = ::GetLastError();
        if (e != ERROR_ALREADY_EXISTS && e != ERROR_FILE_EXISTS) break;
    }
    why = "the file there does not read and could not be moved aside";
    return false;
}

}  // namespace

bool IsKeptOriginal(const fs::path& file) {
    const std::wstring name = file.filename().wstring();
    if (IsGuidNamed(name, kKeptSuffix)) return true;
    constexpr size_t kHashAt = 32 + kKeptHashMark.size(), kExtAt = kHashAt + 8;
    if (name.size() != kExtAt + 5 || name.compare(32, kKeptHashMark.size(), kKeptHashMark) != 0 ||
        name.compare(kExtAt, 5, L".json") != 0)
        return false;
    for (size_t i = kHashAt; i < kExtAt; ++i)
        if (!std::iswxdigit(name[i])) return false;
    return IsGuidNamed(name.substr(0, 32), L"");
}

bool IsProfile(const fs::path& file) { return !IsSaveRecord(file) && IsGuidNamed(WithoutBak(file), L".json"); }

bool IsSaveRecord(const fs::path& file) {
    const std::wstring name = WithoutBak(file);
    return IsGuidNamed(name, L".json") && std::equal(name.begin(), name.begin() + 32, kPaidAwardsId);
}

bool IsUnreadAside(const fs::path& file) {
    constexpr std::wstring_view kMark = L".unread-";
    const std::wstring name = file.filename().wstring();
    const size_t at = name.find(kMark);
    if (at == std::wstring::npos) return false;
    const std::wstring_view digits = std::wstring_view(name).substr(at + kMark.size());
    if (digits.empty() || digits.find_first_not_of(L"0123456789") != std::wstring_view::npos) return false;
    const std::wstring base = name.substr(0, at);
    return IsGuidNamed(base, L".json") || IsGuidNamed(base, L".json.bak");
}

bool Slurp(const fs::path& file, std::string& bytes) {
    std::error_code sizeEc;
    const std::uintmax_t size = fs::file_size(file, sizeEc);
    std::ifstream in(file, std::ios::binary);
    if (!in || sizeEc) return false;
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return bytes.size() == size;
}

bool ProfileFilesIn(const fs::path& dir, std::vector<fs::path>& out) {
    out.clear();
    bool everyEntryAnswered = true;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        // Its own error code: the step to the next entry writes `ec` again, and a failure left in
        // it would be gone by the time the loop is over.
        std::error_code entryEc;
        const bool regular = it->is_regular_file(entryEc);
        if (entryEc) { everyEntryAnswered = false; continue; }
        if (regular && Travels(it->path())) out.push_back(it->path());
    }
    return everyEntryAnswered && !ec;
}

Read ReadBlobFile(const fs::path& file, std::vector<uint8_t>& outBlob, std::optional<std::string>* outMoney) {
    if (outMoney) outMoney->reset();
    if (file.empty()) return Read::Absent;
    std::error_code ec;
    const fs::file_type type = fs::status(file, ec).type();
    if (type == fs::file_type::not_found) return Read::Absent;
    std::string doc;
    if (type != fs::file_type::regular || !Slurp(file, doc)) return Read::CannotOpen;
    std::string magic;
    if (!JsonStr(doc, "magic", magic) || magic != "VCPI") {
        UE_LOGW("player_profile: '%ls' missing/bad magic -- treating as corrupt", file.c_str());
        return Read::Bad;
    }
    std::string blobHex, fnvHex;
    if (!JsonStr(doc, "blob", blobHex) || !JsonStr(doc, "fnv", fnvHex)) return Read::Bad;
    std::vector<uint8_t> blob;
    if (!UnHex(blobHex, blob)) {
        UE_LOGW("player_profile: '%ls' blob hex unparseable -- corrupt", file.c_str());
        return Read::Bad;
    }
    char want[17] = {};
    std::snprintf(want, sizeof(want), "%016llx",
                  static_cast<unsigned long long>(coop::blob_chunks::Fnv64(blob)));
    if (fnvHex != want) {
        UE_LOGW("player_profile: '%ls' FNV mismatch (have %s, stored %s) -- corrupt/tampered",
                file.c_str(), want, fnvHex.c_str());
        return Read::Bad;
    }
    outBlob = std::move(blob);
    std::string money;
    if (outMoney && JsonStr(doc, "money", money)) *outMoney = std::move(money);
    return Read::Ok;
}

bool ParseBlobFile(const fs::path& file, std::vector<uint8_t>& outBlob) {
    return ReadBlobFile(file, outBlob) == Read::Ok;
}

Read ReadProfile(const fs::path& file, std::vector<uint8_t>& outBlob, fs::path* readFrom,
                 std::optional<std::string>* outMoney) {
    const Read primary = ReadBlobFile(file, outBlob, outMoney);
    if (primary == Read::Ok && readFrom) *readFrom = file;
    if (primary == Read::Ok || primary == Read::CannotOpen || file.empty()) return primary;
    const fs::path bak = fs::path(file).concat(L".bak");
    const Read kept = ReadBlobFile(bak, outBlob, outMoney);
    if (kept == Read::Ok && readFrom) *readFrom = bak;
    if (kept == Read::Ok || kept == Read::CannotOpen) return kept;
    return primary == Read::Bad || kept == Read::Bad ? Read::Bad : Read::Absent;
}

std::string FileText(const std::vector<uint8_t>& blob, const std::string& nickJson,
                     const std::optional<std::string>& money) {
    const uint64_t fnv = coop::blob_chunks::Fnv64(blob);
    const long long epoch = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    char fnvhex[17] = {};
    std::snprintf(fnvhex, sizeof(fnvhex), "%016llx", static_cast<unsigned long long>(fnv));
    std::string json = "{\"magic\":\"VCPI\",\"ver\":1,\"fnv\":\"";
    json += fnvhex;
    json += "\",\"nick\":\"";
    json += nickJson;
    json += "\",\"lastSeen\":";
    json += std::to_string(epoch);
    if (money) json += ",\"money\":\"" + *money + "\"";
    json += ",\"blob\":\"";
    json += Hex(blob);
    json += "\"}\n";
    return json;
}

bool WriteProfile(const fs::path& file, const std::vector<uint8_t>& blob, const std::string& nickJson, std::string& why,
                  const std::optional<std::string>& money) {
    std::vector<uint8_t> good;
    const Read there = ReadBlobFile(file, good);
    if (there == Read::CannotOpen) {
        why = "the file there cannot be opened";  // never replaced: nobody knows what it holds
        return false;
    }
    if (there == Read::Bad && !SetUnread(file, why)) return false;
    if (there == Read::Ok) {
        std::string last;
        if (!Slurp(file, last)) {
            why = "the file there cannot be opened";
            return false;
        }
        const atomic_file::Result kept =
            atomic_file::Write(fs::path(file).concat(L".bak"), last, atomic_file::Mode::Replace, atomic_file::Sync::ToDisk);
        if (!kept.ok()) {
            why = "the copy of the file there could not be made: " + atomic_file::Describe(kept);
            return false;
        }
    }
    const atomic_file::Result r =
        atomic_file::Write(file, FileText(blob, nickJson, money), atomic_file::Mode::Replace, atomic_file::Sync::ToDisk);
    if (!r.ok()) why = atomic_file::Describe(r);
    return r.ok();
}

Keep KeepOriginalIn(const fs::path& dir, const std::string& guid, const std::string& text, const std::vector<uint8_t>& blob,
                    fs::path& kept, std::string& why) {
    const std::wstring stem(guid.begin(), guid.end());
    kept = dir / (stem + std::wstring(kKeptSuffix));
    const Keep done = KeepAs(kept, text, blob, why);
    if (done != Keep::Other) return done;
    char hex[9] = {};
    std::snprintf(hex, sizeof(hex), "%08x", static_cast<unsigned>(coop::blob_chunks::Fnv64(blob) >> 32));
    kept = dir / (stem + std::wstring(kKeptHashMark) + std::wstring(hex, hex + 8) + L".json");
    return KeepAs(kept, text, blob, why);
}

}  // namespace coop::player_profile_store::files
