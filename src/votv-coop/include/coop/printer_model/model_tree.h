// coop/printer_model/model_tree.h -- the work area of the models that cross: one folder per process,
// <root>/<process id>/, held by a lock file while the process lives, so a later boot removes only what a dead process
// left. A file is written whole or not at all, within a bound on the folder's bytes and on the disk's free space. Win32,
// no engine; one thread at a time (the module's worker).

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::printer_model {

inline constexpr uint64_t kTreeMaxBytes = 1ull << 30;
inline constexpr uint64_t kTreeKeepFreeBytes = 2ull << 30;
inline constexpr size_t   kTreeMaxPathChars = 300;

// The first `bytes` of a file's id as hex digits, as the work area names it.
std::wstring HexName(const uint8_t* id, size_t bytes);

class Tree {
public:
    Tree() = default;
    ~Tree() { Close(); }
    Tree(const Tree&) = delete;
    Tree& operator=(const Tree&) = delete;

    // Removes every folder under `root` whose lock can be taken. A link is never entered.
    static void Sweep(const std::filesystem::path& root);

    // Makes <root>/<process id>, empty, and takes its lock; true when it is held already. `root`'s parent must exist.
    bool Open(const std::filesystem::path& root);
    // The process's folder, empty while not open. No `\\?\` prefix: it may be handed to the game.
    const std::filesystem::path& Folder() const { return folder_; }
    // Writes `bytes` at `rel` under the folder, making the folders between. False past a bound or on a disk error.
    bool Write(const std::filesystem::path& rel, const std::vector<uint8_t>& bytes);
    // The file at `rel`, of exactly `size` bytes.
    bool Read(const std::filesystem::path& rel, uint32_t size, std::vector<uint8_t>& out) const;
    // Removes the file at `rel`.
    void Remove(const std::filesystem::path& rel);
    bool Exists(const std::filesystem::path& rel) const;
    // Moves the folder `from` to `to`, which must not stand, making the folders above it.
    bool Publish(const std::filesystem::path& from, const std::filesystem::path& to);
    // Removes the folder `rel` and what it holds.
    void DropFolder(const std::filesystem::path& rel);
    // Removes everything but the lock.
    void Empty();
    uint64_t Bytes() const { return bytes_; }
    // Lets the lock go; the folder stays for the next boot's sweep.
    void Close();

private:
    // Makes the folders between the process's folder and `rel`'s last part.
    bool MakeParents(const std::filesystem::path& rel);

    std::filesystem::path folder_;
    void*    lock_ = nullptr;
    uint64_t bytes_ = 0;  // written and not removed
};

}  // namespace coop::printer_model
