// coop/moderation/record_file.h -- what a host's file of records keyed by the proved player id needs, shared by
// the stores that keep one (bans, mutes): the whole-file read, the id's form, a record's fields.
//
// No state and no lock here: each store holds its own, and writes through coop/atomic_file.

#pragma once

#include "coop/text/utf8_codec.h"  // CapUtf8Bytes

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>

namespace coop::record_file {

// What a read of a whole file found. Unreadable covers a path that could not be asked about, a file that would not
// open and a read that failed: a store never rewrites such a file, since it does not know what it holds.
enum class FileState { Absent, Unreadable, Text };

struct WholeFile {
    FileState   state = FileState::Absent;
    std::string text;  // the file's bytes when state is Text
};

WholeFile ReadWhole(const std::filesystem::path& path);

// 32 hex digits, either case.
bool IsHex32(std::string_view s);
// The form a proved player id has: 32 lower-case hex digits.
bool IsLowerHex32(std::string_view s);

// Copy `s` into a fixed field, cut on a UTF-8 boundary below the field's capacity.
template <size_t N>
void SetField(char (&dst)[N], const std::string& s) {
    const std::string cut = coop::text::CapUtf8Bytes(s, N - 1);
    std::memcpy(dst, cut.data(), cut.size());
    dst[cut.size()] = '\0';
}

// The first eight characters of an id for a log line (the id may not be NUL-terminated).
struct ShortId {
    char text[9] = {};
    explicit ShortId(std::string_view id) {
        std::memcpy(text, id.data(), id.size() < 8 ? id.size() : 8);
    }
};

// A record's maker, field `by`, into a field of 33: the lower-cased 32 hex of a guest's id. Absent, empty, of
// another JSON type or not 32 hex reads as the host's (empty): a maker never skips its record.
void ReadMaker(const nlohmann::json& rec, char (&by)[33]);

// A record's text field. False when the field is present and of the wrong type; an absent field leaves `out`
// as it was.
bool ReadString(const nlohmann::json& rec, const char* key, std::string* out);

}  // namespace coop::record_file
