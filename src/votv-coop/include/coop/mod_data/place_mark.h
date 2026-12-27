// coop/mod_data/place_mark.h -- the mark of a folder that keeps a player's files, multivoid-place.txt: one line
// for people, one for us (`place=here`, `place=moved to=<folder>` or `place=taking from=<folder>`), and the
// lock a running game holds on it. Win32 only; any thread.
//
// The lock is the mark held open, so it binds across Windows accounts and network drives:
//   Own     read and write, others may read
//   Beside  read, others may read and write: a second game on the same files
//   Alone   read and write, no sharing: asked for a moment before a change, and it fails while any other
//           handle stands on the mark, this process's own included

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace coop::place_mark {

inline constexpr const wchar_t* kFileName = L"multivoid-place.txt";

enum class Says : uint8_t {
    Nothing,  // no line of ours: an empty file, or a text that does not parse
    Here,
    Moved,    // the files left this folder, for `folder`
    Taking,   // files are being brought into this folder, from `folder`
};

struct Mark {
    Says         says = Says::Nothing;
    std::wstring folder;  // Moved, Taking
};

std::string Text(const Mark& mark);      // the file's two lines, UTF-8
Mark Parse(std::string_view text);       // the first `place=` line decides
std::wstring PathIn(const std::wstring& folder);

enum class Hold : uint8_t { Own, Beside, Alone };

enum class Got : uint8_t {
    Held,
    Sharing,  // another handle stands on it
    Absent,   // no such file or folder
    Refused,  // no access, or a read-only disk or file
    Failed,
};

class Lock {
public:
    Lock() = default;
    ~Lock() { Release(); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

    // Releases what it held, then opens the mark of `folder`. `create`: an absent mark is made, empty; the
    // folder never is.
    Got Take(const std::wstring& folder, Hold how, bool create);
    void Release();
    bool Held() const { return handle_ != nullptr; }
    Hold How() const { return how_; }
    unsigned long Error() const { return error_; }  // of the last Take or Write that failed

    bool Read(Mark& out) const;  // through the handle; false when nothing is held or the read fails
    bool ReadBytes(std::string& out) const;
    // Through the handle: from the start, cut to the new length, flushed. False (logged) when it fails.
    bool Write(const Mark& mark, bool flush = true);
    bool WriteBytes(std::string_view bytes, bool flush = true);

private:
    void*         handle_ = nullptr;
    Hold          how_ = Hold::Own;
    unsigned long error_ = 0;
    std::wstring  path_;
};

// The lock a running game keeps on its folder: Own, else Beside.
enum class Stand : uint8_t {
    Held,
    Busy,     // a change is running there: the folder is not to be used
    Without,  // the mark cannot be opened or written (a read-only disk, no right): go on without a lock
};
Stand StandOn(Lock& lock, const std::wstring& folder, bool create);

// The mark as it stands in `folder`, read sharing read and write, so a held one reads too. False when there is
// no file that reads; `error` then holds the Win32 answer.
bool Peek(const std::wstring& folder, Mark& out, unsigned long* error = nullptr);

}  // namespace coop::place_mark
