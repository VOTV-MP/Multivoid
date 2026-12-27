// coop/content_store/store_files.h -- the Win32 steps of the store: the names of its files, the walk, one read, one write,
// one delete, free space and whether a path is a link. Each answers a step and an error and logs nothing. Every path is the
// long form LongPath made once from the absolute mod data path. Private to coop/content_store.

#pragma once

#include "coop/content_store/store_types.h"  // Id

#include <atomic>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace coop::content_store::files {

enum class Step : uint8_t { None, Open, Info, Read, Write, Delete, Make, Space };
struct Result {
    Step          failedAt = Step::None;
    unsigned long error = 0;   // GetLastError() at the failed step
    bool ok() const { return failedAt == Step::None; }
};
// "<step> failed (Win32 <error>)".
std::string Describe(const Result& r);

// The \\?\ form of `path`, empty when it cannot be made.
std::wstring LongPath(const std::filesystem::path& path);

// ---- names ----
std::wstring NameOf(const Id& id);     // 64 hex digits
std::wstring FolderOf(const Id& id);   // the first two of them
bool IsFolderName(std::wstring_view name);   // two hex digits
bool ParseName(std::wstring_view name, Id& out);
// The temporary atomic_file writes beside a kept file: <64 hex>.<pid>.tmp.
bool ParseTempName(std::wstring_view name, unsigned long& pid);

// ---- the disk ----

struct Listed {
    std::wstring name;
    bool         folder = false;
    bool         link = false;    // a junction or a symbolic link
    bool         plain = false;   // a file with no reparse point
    uint64_t     size = 0;
    uint64_t     date = 0;        // last written, in NowDate's units
};

// The entries of a folder; none when it is absent or cannot be listed.
void List(const std::wstring& folder, std::vector<Listed>& out);
// One path by name. False when nothing stands there or it cannot be asked.
bool Stat(const std::wstring& path, Listed& out);
bool IsLink(const std::wstring& path);

enum class ReadEnd : uint8_t { Whole, Gone, OtherSize, Failed };

// One file opened once, sharing read and delete; closed with the object.
class Reader {
public:
    Reader() = default;
    ~Reader() { Close(); }
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    // Whole: `out` holds the `bytes` of a plain file of exactly that size. OtherSize: a plain file of DiskBytes(), not read.
    ReadEnd Read(const std::wstring& path, uint32_t bytes, std::vector<uint8_t>& out);
    uint64_t DiskBytes() const { return disk_; }
    uint64_t Date() const { return date_; }
    bool SetDate(uint64_t date);
    void Close();

private:
    void*    handle_ = nullptr;
    uint64_t disk_ = 0;
    uint64_t date_ = 0;
};

// A new file, whole or not at all. `stands`: something of that name is there already.
Result WriteNew(const std::wstring& path, const std::vector<uint8_t>& bytes, bool& stands);
// A plain file; one already gone is done.
Result Delete(const std::wstring& path);
// One level; a folder that stands is done.
Result MakeFolder(const std::wstring& path);
Result FreeBytes(const std::wstring& folder, uint64_t& out);

// ---- every file of a store ----

enum class Swept : uint8_t {
    All,       // none is left
    Left,      // one did not go: `standing` has the kept ones, `first` and `firstPath` the first failure
    Link,      // the folder, or one inside it, is a link: nothing more is deleted
    Stopped,   // `stop` was set
};

// Deletes every kept file and every temporary of one under the content folder `root`, in its two-hex folders and
// nowhere else. A folder that is not there holds none.
Swept DeleteOwn(const std::wstring& root, const std::atomic<bool>& stop, std::vector<Id>& standing, Result& first,
                std::wstring& firstPath);

uint64_t NowDate();   // FILETIME ticks
inline constexpr uint64_t kDay = 864000000000ull;

}  // namespace coop::content_store::files
