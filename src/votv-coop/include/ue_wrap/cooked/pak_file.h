// ue_wrap/cooked/pak_file.h -- an uncompressed, unencrypted .pak of version 11, made in memory from whole files: each
// file behind its record header, then the primary index, the path hash index, the full directory index and the footer.
//
// Format knowledge: trumank/repak (MIT / Apache-2.0), see THIRD-PARTY-NOTICES.md.
//
// Pure: no engine object, no global state, any thread. The same input gives the same bytes.

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ue_wrap::pak_file {

struct File {
    std::string path;                             // ASCII, relative to the mount point, '/' between folders
    const std::vector<uint8_t>* data = nullptr;   // never null; read during Build only
};

// Writes the pak of `files`, in the order given, mounted at `mount`, into `out`. nullptr when built; otherwise a short
// phrase for a log line, with `out` empty.
const char* Build(std::string_view mount, const std::vector<File>& files, std::vector<uint8_t>& out);

}  // namespace ue_wrap::pak_file
