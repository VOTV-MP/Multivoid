// coop/permissions/home_seal.h -- the file `home` in a server folder: one line `bound=<value>`, naming the PC
// the folder's rights were made on (coop/net/machine_id's binding, handed in). Rights made on another PC are not
// this server's: before a store is read they are set aside, as a player key of another PC is. Engine-free and
// silent: a caller logs what a claim says.

#pragma once

#include <filesystem>
#include <string>

namespace coop::permissions {

inline constexpr const wchar_t* kHomeFile = L"home";

// What a claim of a server folder answered.
struct HomeClaim {
    bool ok = false;              // what stands in `permissions` may be read
    bool marked = false;          // the folder carries this PC's mark: a change may be written into it
    bool unjudged = false;        // !ok because the folder's mark cannot be compared with this PC
    std::filesystem::path aside;  // where another PC's `permissions` went; empty when nothing moved
    std::string why;              // !ok or !marked: what stood in the way, for the log
};

// Claims `serverDir` for the PC whose binding is `mine`, before its `permissions` folder is read. A seal that
// names this PC is left as it is. With no seal one is written. A seal that names another PC has the folder's
// `permissions` renamed `permissions.foreign-<UTC>` first and is written anew. A seal that cannot be compared (a
// file that cannot be read or holds no binding, or a PC whose id could not be read on either side) is left as it
// is while `permissions` holds a file, and nothing there may be read; with no file there it is written anew.
// Not ok when the rename fails, or the write does while `permissions` holds a file; with none there a failed
// write leaves the folder ok and unmarked.
HomeClaim ClaimHome(const std::filesystem::path& serverDir, const std::string& mine);

}  // namespace coop::permissions
