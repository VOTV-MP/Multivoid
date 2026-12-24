// coop/printer_model/model_file.cpp -- see coop/printer_model/model_file.h.

#include "coop/printer_model/model_file.h"

#include "coop/object_content/content_adapter.h"
#include "coop/object_content/formats/png.h"
#include "coop/object_content/formats/png_decode.h"
#include "coop/printer_model/model_cfg.h"
#include "coop/printer_model/model_names.h"
#include "coop/printer_model/model_text.h"

#include "miniz.h"

#include <algorithm>
#include <cstring>
#include <new>
#include <tuple>
#include <utility>

namespace coop::printer_model {
namespace {

namespace OC = coop::object_content;
namespace PD = coop::object_content::formats::png_decode;

constexpr uint8_t kMagic[4] = {'V', 'P', 'M', '1'};
constexpr size_t kHeaderBytes = 8;    // the magic, the version, the count
constexpr size_t kIhdrSizeAt = 16;    // a PNG's width and height, behind its signature and its IHDR's length and type

void PutU16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v));
    out.push_back(static_cast<uint8_t>(v >> 8));
}

void PutU32(std::vector<uint8_t>& out, uint32_t v) {
    PutU16(out, static_cast<uint16_t>(v));
    PutU16(out, static_cast<uint16_t>(v >> 16));
}

// A cursor over the file: every read is held to what is left.
struct Bytes {
    const uint8_t* at;
    size_t left;

    bool Take(size_t n, const uint8_t*& out) {
        if (n > left) return false;
        out = at;
        at += n;
        left -= n;
        return true;
    }
    bool U8(uint8_t& v) {
        const uint8_t* p = nullptr;
        if (!Take(1, p)) return false;
        v = p[0];
        return true;
    }
    bool U16(uint16_t& v) {
        const uint8_t* p = nullptr;
        if (!Take(2, p)) return false;
        v = static_cast<uint16_t>(p[0] | (p[1] << 8));
        return true;
    }
    bool U32(uint32_t& v) {
        uint16_t lo = 0, hi = 0;
        if (!U16(lo) || !U16(hi)) return false;
        v = static_cast<uint32_t>(lo) | (static_cast<uint32_t>(hi) << 16);
        return true;
    }
};

// One entry as found: views into the file.
struct Found {
    Role role = Role::Obj;
    std::string_view name;
    uint32_t rawBytes = 0;
    const uint8_t* packed = nullptr;
    uint32_t packedBytes = 0;
};

bool IsTexture(Role role) { return role >= Role::Diffuse; }

size_t RawBound(Role role) {
    if (role == Role::Obj) return kObjMaxBytes;
    if (role == Role::Mtl) return kMtlMaxBytes;
    if (role == Role::Cfg) return kCfgMaxBytes;
    return kFileMaxBytes;
}

// The entries of the file, in order and within their bounds, nothing allocated but the list of at most kFileMaxEntries.
Refusal Walk(Bytes file, std::vector<Found>& found) {
    const uint8_t* magic = nullptr;
    uint16_t version = 0, count = 0;
    if (!file.Take(sizeof(kMagic), magic) || std::memcmp(magic, kMagic, sizeof(kMagic)) != 0) return Refusal::BadMagic;
    if (!file.U16(version) || !file.U16(count)) return Refusal::Truncated;
    if (version != kFileVersion) return Refusal::BadVersion;
    if (count < 1 || count > kFileMaxEntries) return Refusal::TooManyEntries;
    found.reserve(count);
    std::u32string lastFold;
    for (uint32_t i = 0; i < count; ++i) {
        uint8_t role = 0, nameBytes = 0;
        const uint8_t* name = nullptr;
        Found f;
        if (!file.U8(role) || !file.U8(nameBytes) || !file.Take(nameBytes, name) || !file.U32(f.rawBytes) ||
            !file.U32(f.packedBytes))
            return Refusal::Truncated;
        if (role > static_cast<uint8_t>(Role::Emissive)) return Refusal::BadRole;
        f.role = static_cast<Role>(role);
        f.name = std::string_view(reinterpret_cast<const char*>(name), nameBytes);
        if (i == 0 && f.role != Role::Obj) return Refusal::NoObj;
        if (IsTexture(f.role) ? CheckTextureName(f.name) != Refusal::None : !f.name.empty()) return Refusal::BadName;
        // Strictly upward by role and then by name without case: a text stands once, and no two textures of a role share a
        // file name on a disc that does not tell case apart.
        std::u32string fold = FoldName(f.name);
        if (i > 0 && std::tie(found.back().role, lastFold) >= std::tie(f.role, fold)) return Refusal::BadOrder;
        lastFold = std::move(fold);
        if (f.rawBytes > RawBound(f.role)) return Refusal::TooLarge;
        if (IsTexture(f.role) && f.packedBytes != f.rawBytes) return Refusal::BadStream;
        if (!file.Take(f.packedBytes, f.packed)) return Refusal::Truncated;
        found.push_back(f);
    }
    return file.left ? Refusal::Trailing : Refusal::None;
}

// The pinned layout and the size of every texture, read from the headers: no pixel is decoded before all of them pass.
Refusal CheckPictures(const std::vector<Found>& found) {
    uint64_t pixels = 0;
    for (const Found& f : found) {
        if (!IsTexture(f.role)) continue;
        OC::ObjectFacts facts;
        facts.boundBytes = kFileMaxBytes;
        switch (OC::formats::WalkPng(f.packed, f.packedBytes, facts)) {
        case OC::FormatResult::Ok: break;
        case OC::FormatResult::Grammar: return Refusal::BadChunk;
        default: return Refusal::BadHeader;
        }
        const uint8_t* const at = f.packed + kIhdrSizeAt;
        uint32_t side[2] = {};
        for (int i = 0; i < 2; ++i)
            side[i] = (uint32_t{at[i * 4]} << 24) | (uint32_t{at[i * 4 + 1]} << 16) | (uint32_t{at[i * 4 + 2]} << 8) |
                      uint32_t{at[i * 4 + 3]};
        if (side[0] < 1 || side[1] < 1 || side[0] > kTextureMaxSide || side[1] > kTextureMaxSide) return Refusal::ImageSize;
        pixels += static_cast<uint64_t>(side[0]) * side[1];
        if (pixels > kTextureMaxPixels) return Refusal::TooManyPixels;
    }
    return Refusal::None;
}

// A text entry inflated into a buffer of exactly its announced length, which the stream must fill to the last byte.
Refusal Inflate(const Found& f, std::string& out) {
    out.assign(f.rawBytes, '\0');
    tinfl_decompressor inflater;
    tinfl_init(&inflater);
    size_t inBytes = f.packedBytes, outBytes = out.size();
    auto* const to = reinterpret_cast<mz_uint8*>(out.data());
    const tinfl_status status = tinfl_decompress(&inflater, f.packed, &inBytes, to, to, &outBytes,
                                                 TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    if (status == TINFL_STATUS_HAS_MORE_OUTPUT) return Refusal::Bomb;
    if (status != TINFL_STATUS_DONE || inBytes != f.packedBytes) return Refusal::BadStream;
    return outBytes == out.size() ? Refusal::None : Refusal::Short;
}

// The texts: each inflated, read by its own reader, and equal to what that reader writes.
Refusal ReadTexts(const std::vector<Found>& found, Model& out) {
    for (const Found& f : found) {
        if (IsTexture(f.role)) continue;
        out.hasMtl = out.hasMtl || f.role == Role::Mtl;
        out.hasCfg = out.hasCfg || f.role == Role::Cfg;
    }
    for (const Found& f : found) {
        if (IsTexture(f.role)) continue;
        std::string text, written;
        Refusal why = Inflate(f, text);
        if (why != Refusal::None) return why;
        if (f.role == Role::Obj) {
            ObjText obj;
            why = ReadObj(text, out.hasMtl, obj);
            if (why == Refusal::None && obj.sawMtllib != out.hasMtl) why = Refusal::MtlMismatch;
            written = std::move(obj.text);
        } else {
            why = f.role == Role::Mtl ? ReadMtl(text, written) : ReadCfg(text, written);
        }
        if (why != Refusal::None) return why;
        if (written != text) return Refusal::NotCanonical;
        (f.role == Role::Obj ? out.obj : f.role == Role::Mtl ? out.mtl : out.cfg) = std::move(text);
    }
    return Refusal::None;
}

Refusal DecodeRefusal(PD::Refusal why) {
    switch (why) {
    case PD::Refusal::None: return Refusal::None;
    case PD::Refusal::Bomb: return Refusal::Bomb;
    case PD::Refusal::Short: return Refusal::Short;
    case PD::Refusal::Zlib:
    case PD::Refusal::Adler:
    case PD::Refusal::Trailing: return Refusal::BadStream;
    case PD::Refusal::Filter: return Refusal::BadFilter;
    case PD::Refusal::Size: return Refusal::ImageSize;
    case PD::Refusal::Header: return Refusal::BadHeader;
    case PD::Refusal::Memory: return Refusal::Memory;
    default: return Refusal::BadChunk;
    }
}

Refusal Read(const uint8_t* bytes, size_t len, Model& out) {
    if (len > kFileMaxBytes) return Refusal::TooLarge;
    if (!bytes || len < kHeaderBytes) return Refusal::BadMagic;
    std::vector<Found> found;
    Refusal why = Walk(Bytes{bytes, len}, found);
    if (why == Refusal::None) why = CheckPictures(found);
    if (why == Refusal::None) why = ReadTexts(found, out);
    if (why != Refusal::None) return why;
    PD::Image pixels;
    for (const Found& f : found) {
        if (!IsTexture(f.role)) continue;
        why = DecodeRefusal(PD::Decode(f.packed, f.packedBytes, pixels, kTextureMaxSide));
        if (why != Refusal::None) return why;
        out.textures.push_back(Texture{f.role, std::string(f.name), {f.packed, f.packed + f.packedBytes}});
    }
    return Refusal::None;
}

Entry TextEntry(Role role, const std::string& text, bool& ok) {
    Entry e;
    e.role = role;
    e.rawBytes = static_cast<uint32_t>(text.size());
    ok = ok && PackText(text, e.packed);
    return e;
}

}  // namespace

bool PackText(std::string_view text, std::vector<uint8_t>& packed) {
    packed.clear();
    mz_ulong bound = mz_compressBound(static_cast<mz_ulong>(text.size()));
    packed.resize(bound);
    const auto* const from = reinterpret_cast<const unsigned char*>(text.data() ? text.data() : "");
    if (mz_compress2(packed.data(), &bound, from, static_cast<mz_ulong>(text.size()), MZ_DEFAULT_LEVEL) != MZ_OK) {
        packed.clear();
        return false;
    }
    packed.resize(bound);
    return true;
}

Refusal Serialize(const std::vector<Entry>& entries, std::vector<uint8_t>& out) {
    out.clear();
    if (entries.size() > kFileMaxEntries) return Refusal::TooManyEntries;
    size_t total = kHeaderBytes;
    for (const Entry& e : entries) {
        if (e.name.size() > 255) return Refusal::BadName;
        if (e.packed.size() > UINT32_MAX) return Refusal::TooLarge;
        total += 10 + e.name.size() + e.packed.size();
    }
    try {
        out.reserve(total);
        out.insert(out.end(), kMagic, kMagic + sizeof(kMagic));
        PutU16(out, kFileVersion);
        PutU16(out, static_cast<uint16_t>(entries.size()));
        for (const Entry& e : entries) {
            out.push_back(static_cast<uint8_t>(e.role));
            out.push_back(static_cast<uint8_t>(e.name.size()));
            out.insert(out.end(), e.name.begin(), e.name.end());
            PutU32(out, e.rawBytes);
            PutU32(out, static_cast<uint32_t>(e.packed.size()));
            out.insert(out.end(), e.packed.begin(), e.packed.end());
        }
    } catch (const std::bad_alloc&) {
        out.clear();
        return Refusal::Memory;
    }
    return Refusal::None;
}

Refusal WriteModel(const Model& model, std::vector<uint8_t>& out) {
    out.clear();
    try {
        std::vector<Entry> entries;
        bool packed = true;
        entries.push_back(TextEntry(Role::Obj, model.obj, packed));
        if (model.hasMtl) entries.push_back(TextEntry(Role::Mtl, model.mtl, packed));
        if (model.hasCfg) entries.push_back(TextEntry(Role::Cfg, model.cfg, packed));
        if (!packed) return Refusal::Memory;
        std::vector<std::pair<std::pair<Role, std::u32string>, const Texture*>> order;
        order.reserve(model.textures.size());
        for (const Texture& t : model.textures) {
            if (!IsTexture(t.role)) return Refusal::BadRole;
            order.push_back({{t.role, FoldName(t.name)}, &t});
        }
        std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [key, t] : order)
            entries.push_back(Entry{t->role, t->name, static_cast<uint32_t>(t->png.size()), t->png});
        return Serialize(entries, out);
    } catch (const std::bad_alloc&) {
        out.clear();
        return Refusal::Memory;
    }
}

Refusal ReadModel(const uint8_t* bytes, size_t len, Model& out) {
    out = Model{};
    Refusal why = Refusal::Memory;
    try {
        why = Read(bytes, len, out);
    } catch (const std::bad_alloc&) {
        why = Refusal::Memory;
    }
    if (why != Refusal::None) out = Model{};
    return why;
}

}  // namespace coop::printer_model
