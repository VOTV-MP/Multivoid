// coop/printer_model/model_folder.h -- the raw folder of a printer model as its identity reads it: every file, subfolders
// included, but the root's `icon.png` (the game renders and writes it when the folder has none), in the order of their
// paths. The hash over them is what names a model to a peer. The game thread's hash and the host's converter read a folder
// through this, so both name the same bytes alike. Pure Win32 and standard library, any thread.

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::printer_model {

struct FolderFile {
    std::wstring rel;  // the path inside the folder, lower case, '/' separated
    std::filesystem::path path;
    uint64_t size = 0;
    int64_t time = 0;
};

// The folder's files. False when it cannot be listed whole or holds no <name>.obj.
bool ListFolder(const std::filesystem::path& dir, const std::wstring& name, std::vector<FolderFile>& out);

// What a listing says of a folder without reading it: each file's path, size and change time.
uint64_t ListSignature(const std::vector<FolderFile>& files);

// The hash over a listing's files: each one's path in UTF-8, its size and its bytes. Add them in the listing's order.
class FolderHash {
public:
    // Reads `file` through. Its bytes go to `keep` when given, which fails for a file longer than listed. False when the
    // file cannot be opened or read.
    bool Add(const FolderFile& file, std::vector<uint8_t>* keep = nullptr);
    uint64_t Value() const { return hash_ ? hash_ : 1; }  // never 0

private:
    uint64_t hash_ = 0xcbf29ce484222325ull;
};

}  // namespace coop::printer_model
