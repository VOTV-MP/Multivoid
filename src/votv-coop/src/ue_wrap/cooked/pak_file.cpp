// ue_wrap/cooked/pak_file.cpp -- see the header. The layout: a 53-byte record header and the data for each file, then
// the primary index, the path hash index, the full directory index and the 221-byte footer.

#include "ue_wrap/cooked/pak_file.h"

#include "package_bytes.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include <array>
#include <map>

namespace ue_wrap::pak_file {

namespace {

using cooked::Bytes;
using Digest = std::array<uint8_t, 20>;

constexpr uint32_t kMagic = 0x5A6F12E1;
constexpr uint32_t kVersion = 11;
constexpr uint64_t kSeed = 0;   // of the path hashes

bool Sha1(const uint8_t* data, size_t len, Digest& out) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (::BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA1_ALGORITHM, nullptr, 0) != 0) return false;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = ::BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0;
    if (ok && len != 0)
        ok = ::BCryptHashData(hash, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0) == 0;
    if (ok) ok = ::BCryptFinishHash(hash, out.data(), static_cast<ULONG>(out.size()), 0) == 0;
    if (hash) ::BCryptDestroyHash(hash);
    ::BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

// FNV-1a 64 over the lower-cased path in UTF-16LE.
uint64_t PathHash(const std::string& path) {
    uint64_t h = 0xCBF29CE484222325ull + kSeed;
    for (const char c : path) {
        const char lower = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        for (const uint8_t byte : {static_cast<uint8_t>(lower), uint8_t{0}}) h = (h ^ byte) * 0x100000001B3ull;
    }
    return h;
}

struct Placed {
    uint64_t offset;
    uint64_t size;
};

// The index entry of an uncompressed, unencrypted file, bit packed: bits 31, 30 and 29 say that the offset, the
// uncompressed size and the size fit in 32 bits; no other field is set.
void EncodedEntry(Bytes& out, const Placed& placed) {
    uint32_t flags = 1u << 29;
    if (placed.offset <= 0xFFFFFFFFu) flags |= 1u << 31;
    if (placed.size <= 0xFFFFFFFFu) flags |= 1u << 30;
    out.U32(flags);
    for (const uint64_t value : {placed.offset, placed.size}) {
        if (value <= 0xFFFFFFFFu) out.U32(static_cast<uint32_t>(value));
        else out.Put(value);
    }
}

}  // namespace

const char* Build(std::string_view mount, const std::vector<File>& files, std::vector<uint8_t>& out) {
    out.clear();
    if (mount.empty()) return "no mount point";
    cooked::NameTable none;   // the pak's strings are written in place, never through a name table
    Bytes body(none);
    std::map<std::string, Placed> placed;   // in the paths' byte order, as both indexes list them
    for (const File& file : files) {
        if (file.data == nullptr || file.path.empty() || file.path.back() == '/')
            return "a file without a name or bytes";
        for (const char c : file.path) {
            if (static_cast<unsigned char>(c) >= 0x80 || c == 0) return "a path is not plain text";
        }
        const std::vector<uint8_t>& data = *file.data;
        if (!placed.emplace(file.path, Placed{body.Size(), data.size()}).second) return "two files have one path";
        Digest digest;
        if (!Sha1(data.data(), data.size(), digest)) return "a file could not be hashed";
        body.I64(0);   // the record before the data carries offset 0
        body.I64(static_cast<int64_t>(data.size()));
        body.I64(static_cast<int64_t>(data.size()));
        body.U32(0);   // no compression
        body.Raw(digest.data(), digest.size());
        body.U8(0);    // not encrypted
        body.U32(0);   // block size
        body.Raw(data.data(), data.size());
    }

    Bytes encoded(none), hashes(none);
    // Folder ("VotV/Content/", or "/" for the mount point itself) to its files, each with its entry's offset. A folder
    // with no file of its own is listed too.
    std::map<std::string, std::map<std::string, int32_t>> folders;
    hashes.I32(static_cast<int32_t>(placed.size()));
    for (const auto& [path, where] : placed) {
        const int32_t at = static_cast<int32_t>(encoded.Size());
        EncodedEntry(encoded, where);
        hashes.Put(PathHash(path));
        hashes.I32(at);
        folders["/"];
        for (size_t slash = path.find('/'); slash != std::string::npos; slash = path.find('/', slash + 1))
            folders[path.substr(0, slash + 1)];
        const size_t last = path.rfind('/');
        const std::string folder = last == std::string::npos ? std::string("/") : path.substr(0, last + 1);
        folders[folder][path.substr(folder == "/" ? 0 : folder.size())] = at;
    }
    hashes.I32(0);   // no pruned directory index inside it

    Bytes directory(none);
    directory.I32(static_cast<int32_t>(folders.size()));
    for (const auto& [folder, names] : folders) {
        directory.String(folder);
        directory.I32(static_cast<int32_t>(names.size()));
        for (const auto& [name, at] : names) {
            directory.String(name);
            directory.I32(at);
        }
    }

    Bytes index(none);
    index.String(mount);
    index.I32(static_cast<int32_t>(files.size()));
    index.Put(kSeed);
    const size_t indexSize = index.Size() + 2 * (4 + 8 + 8 + 20) + 4 + encoded.Size() + 4;
    const size_t indexOffset = body.Size();
    size_t sectionOffset = indexOffset + indexSize;
    for (const Bytes* section : {static_cast<const Bytes*>(&hashes), static_cast<const Bytes*>(&directory)}) {
        Digest digest;
        if (!Sha1(section->b.data(), section->Size(), digest)) return "an index could not be hashed";
        index.I32(1);   // present
        index.I64(static_cast<int64_t>(sectionOffset));
        index.I64(static_cast<int64_t>(section->Size()));
        index.Raw(digest.data(), digest.size());
        sectionOffset += section->Size();
    }
    index.I32(static_cast<int32_t>(encoded.Size()));
    index.Raw(encoded.b.data(), encoded.Size());
    index.I32(0);   // no entries outside the encoded blob

    Digest digest;
    if (!Sha1(index.b.data(), index.Size(), digest)) return "the index could not be hashed";
    out = std::move(body.b);
    for (const Bytes* part : {static_cast<const Bytes*>(&index), static_cast<const Bytes*>(&hashes),
                              static_cast<const Bytes*>(&directory)})
        out.insert(out.end(), part->b.begin(), part->b.end());
    Bytes footer(none);
    footer.Zeros(16);   // encryption key guid
    footer.U8(0);       // index not encrypted
    footer.U32(kMagic);
    footer.U32(kVersion);
    footer.I64(static_cast<int64_t>(indexOffset));
    footer.I64(static_cast<int64_t>(indexSize));
    footer.Raw(digest.data(), digest.size());
    footer.Zeros(5 * 32);   // compression method names
    out.insert(out.end(), footer.b.begin(), footer.b.end());
    return nullptr;
}

}  // namespace ue_wrap::pak_file
