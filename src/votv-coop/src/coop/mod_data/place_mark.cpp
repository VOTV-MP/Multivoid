// coop/mod_data/place_mark.cpp -- see coop/mod_data/place_mark.h.

#include "coop/mod_data/place_mark.h"

#include "coop/mod_data/place_rules.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace coop::place_mark {
namespace {

constexpr size_t kMaxBytes = 16 * 1024;
constexpr std::string_view kLine = "place=";
constexpr std::string_view kHere = "here";
constexpr std::string_view kMoved = "moved to=";
constexpr std::string_view kTaking = "taking from=";

bool ReadAll(HANDLE h, std::string& out) {
    LARGE_INTEGER start{};
    if (!::SetFilePointerEx(h, start, nullptr, FILE_BEGIN)) return false;
    out.assign(kMaxBytes, '\0');
    size_t got = 0;
    while (got < out.size()) {
        DWORD n = 0;
        if (!::ReadFile(h, &out[got], static_cast<DWORD>(out.size() - got), &n, nullptr)) return false;
        if (n == 0) break;
        got += n;
    }
    out.resize(got);
    return true;
}

// Whether the handle leads to another file by a link or a second name. `otherReparse`: a reparse point of
// another kind, a cloud file's placeholder. `judged` false: it could not be asked.
bool IsLinkReparse(HANDLE h, bool& otherReparse, bool& judged) {
    BY_HANDLE_FILE_INFORMATION info{};
    FILE_ATTRIBUTE_TAG_INFO tag{};
    judged = ::GetFileInformationByHandle(h, &info) != 0;
    if (!judged) return false;
    // The tag is asked only of a reparse point: FAT and exFAT do not answer that question at all.
    const bool reparse = (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
    if (reparse) judged = ::GetFileInformationByHandleEx(h, FileAttributeTagInfo, &tag, sizeof(tag)) != 0;
    if (!judged) return false;
    otherReparse = reparse && !IsReparseTagNameSurrogate(tag.ReparseTag);
    return (reparse && !otherReparse) || info.nNumberOfLinks > 1;
}

}  // namespace

std::string Text(const Mark& mark) {
    switch (mark.says) {
    case Says::Here:
        return "Multivoid keeps a player's files here.\nplace=here\n";
    case Says::Moved:
        return "Multivoid moved a player's files out of this folder, to the one below.\nplace=moved to=" +
               coop::text::ToUtf8Exact(mark.folder) + "\n";
    case Says::Taking:
        return "Multivoid is bringing a player's files into this folder, from the one below.\nplace=taking from=" +
               coop::text::ToUtf8Exact(mark.folder) + "\n";
    case Says::Nothing:
        break;
    }
    return {};
}

Mark Parse(std::string_view text) {
    Mark mark;
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        std::string_view line = text.substr(0, nl);
        text.remove_prefix(nl == std::string_view::npos ? text.size() : nl + 1);
        while (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.substr(0, kLine.size()) != kLine) continue;
        line.remove_prefix(kLine.size());
        std::string_view folder;
        Says says = Says::Nothing;
        if (line == kHere) {
            mark.says = Says::Here;
        } else if (line.substr(0, kMoved.size()) == kMoved) {
            says = Says::Moved;
            folder = line.substr(kMoved.size());
        } else if (line.substr(0, kTaking.size()) == kTaking) {
            says = Says::Taking;
            folder = line.substr(kTaking.size());
        }
        if (!folder.empty() && coop::text::FromUtf8Strict(folder.data(), folder.size(), &mark.folder)) mark.says = says;
        break;
    }
    return mark;
}

std::wstring PathIn(const std::wstring& folder) {
    std::wstring path = folder;
    if (!path.empty() && path.back() != L'\\') path += L'\\';
    return path + kFileName;
}

void Lock::Release() {
    if (handle_) ::CloseHandle(handle_);
    handle_ = nullptr;
}

Got Lock::Take(const std::wstring& folder, Hold how, bool create) {
    Release();
    how_ = how;
    path_ = PathIn(folder);
    const DWORD access = how == Hold::Beside ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE;
    const DWORD share = how == Hold::Own ? FILE_SHARE_READ
                        : how == Hold::Beside ? FILE_SHARE_READ | FILE_SHARE_WRITE
                                              : 0;
    const DWORD open = create ? OPEN_ALWAYS : OPEN_EXISTING;
    // A hold that may write looks at the mark itself first: one that is a link, symbolic or hard, leads to
    // another file, which a write would overwrite. Beside only reads.
    const DWORD itself = how == Hold::Beside ? 0 : FILE_FLAG_OPEN_REPARSE_POINT;
    HANDLE h = ::CreateFileW(path_.c_str(), access, share, nullptr, open, FILE_ATTRIBUTE_NORMAL | itself, nullptr);
    if (h != INVALID_HANDLE_VALUE && itself) {
        bool cloud = false, judged = false;
        const bool link = IsLinkReparse(h, cloud, judged);
        if (!judged || link) {  // a file that cannot be judged is not written
            if (link)
                UE_LOGW("data_place: the mark %s is a link or has a second name, so it is not written",
                        place_rules::ForLog(path_).c_str());
            ::CloseHandle(h);
            error_ = ERROR_ACCESS_DENIED;
            return Got::Refused;
        }
        if (cloud) {  // a cloud file's placeholder: its content is read through the ordinary open
            ::CloseHandle(h);
            h = ::CreateFileW(path_.c_str(), access, share, nullptr, open, FILE_ATTRIBUTE_NORMAL, nullptr);
        }
    }
    if (h != INVALID_HANDLE_VALUE) {
        handle_ = h;
        error_ = 0;
        return Got::Held;
    }
    error_ = ::GetLastError();
    switch (error_) {
    case ERROR_SHARING_VIOLATION: return Got::Sharing;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:    return Got::Absent;
    case ERROR_ACCESS_DENIED:
    case ERROR_WRITE_PROTECT:     return Got::Refused;
    default:                      return Got::Failed;
    }
}

bool Lock::ReadBytes(std::string& out) const { return handle_ && ReadAll(handle_, out); }

bool Lock::Read(Mark& out) const {
    std::string text;
    if (!ReadBytes(text)) return false;
    out = Parse(text);
    return true;
}

bool Lock::Write(const Mark& mark, bool flush) { return WriteBytes(Text(mark), flush); }

bool Lock::WriteBytes(std::string_view text, bool flush) {
    error_ = ERROR_INVALID_HANDLE;
    bool ok = handle_ != nullptr;
    if (ok) {
        LARGE_INTEGER start{};
        DWORD wrote = 0;
        ok = ::SetFilePointerEx(handle_, start, nullptr, FILE_BEGIN) &&
             ::WriteFile(handle_, text.data(), static_cast<DWORD>(text.size()), &wrote, nullptr) &&
             wrote == text.size() && ::SetEndOfFile(handle_) && (!flush || ::FlushFileBuffers(handle_));
        error_ = ok ? 0 : ::GetLastError();
    }
    if (!ok) UE_LOGW("data_place: the mark %s was not written (error %lu)", place_rules::ForLog(path_).c_str(), error_);
    return ok;
}

Stand StandOn(Lock& lock, const std::wstring& folder, bool create) {
    if (lock.Take(folder, Hold::Own, create) == Got::Held) return Stand::Held;
    switch (lock.Take(folder, Hold::Beside, false)) {
    case Got::Held:    return Stand::Held;
    case Got::Sharing: return Stand::Busy;
    case Got::Absent:
    case Got::Refused:
    case Got::Failed:  break;
    }
    return Stand::Without;
}

bool Peek(const std::wstring& folder, Mark& out, unsigned long* error) {
    const HANDLE h = ::CreateFileW(PathIn(folder).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (error) *error = ::GetLastError();
        return false;
    }
    std::string text;
    const bool read = ReadAll(h, text);
    if (!read && error) *error = ::GetLastError();
    ::CloseHandle(h);
    if (read) out = Parse(text);
    return read;
}

}  // namespace coop::place_mark
