// coop/content_policy/server_memory_table.h -- the table behind server_memory.h: a row per server, the file's
// grammar and the read before a write. Private to coop/content_policy: server_memory.cpp and its selftest.

#pragma once

#include "coop/content_policy/content_kind.h"
#include "coop/content_policy/server_answer.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace coop::content_policy::server_memory {

inline constexpr const char* kWhyTooLong = "longer than a line may be";

struct Row {
    std::string key;
    Answer      answers[kKindCount] = {};
    std::string nick;
    std::string date;
};

// The lines a read did not take, and why the first of them.
struct Report {
    size_t      skipped = 0;
    size_t      firstLine = 0;
    const char* firstWhy = nullptr;
    void Note(size_t line, const char* why) {
        if (skipped++ == 0) { firstLine = line; firstWhy = why; }
    }
};

// A nick as it may stand in the file, and what a host's nick becomes on its way there.
bool IsCleanNick(const std::string& nick);
std::string CleanNick(const std::string& raw);

// The kind of a file's token, -1 for one this build does not know.
int FindKind(std::string_view token);

// Whether any kind has an answer.
bool AnyAnswered(const Answer (&answers)[kKindCount]);

// The file's text to rows and back.
std::vector<Row> Parse(std::string_view text, Report& rep);
std::string Serialize(const std::vector<Row>& rows);

// This server's row takes `answers`, and goes when none is left. True when a row was added, dropped or changed.
bool ApplyStore(std::vector<Row>& rows, const std::string& key, const std::string& nick,
                const Answer (&answers)[kKindCount], bool confirmed, const std::string& date);
const Row* Find(const std::vector<Row>& rows, const std::string& key);

// The file's lines as they stand, into `rows`; false when there is a file and it cannot be read.
bool ReadTable(const std::filesystem::path& path, std::vector<Row>& rows);
// One server's new answers into the file at `path`, read again first, and into `table`, this run's.
bool StoreAt(const std::filesystem::path& path, std::vector<Row>& table, const std::string& hostKey,
             const std::string& nick, const Answer (&answers)[kKindCount], bool confirmed, const std::string& date);

}  // namespace coop::content_policy::server_memory
