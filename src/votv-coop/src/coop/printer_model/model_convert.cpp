// coop/printer_model/model_convert.cpp -- see coop/printer_model/model_convert.h.

#include "coop/printer_model/model_convert.h"

#include "coop/net/sha256.h"
#include "coop/printer_model/model_cfg.h"
#include "coop/printer_model/model_file.h"
#include "coop/printer_model/model_folder.h"
#include "coop/printer_model/model_names.h"
#include "coop/printer_model/model_png.h"
#include "coop/printer_model/model_text.h"
#include "coop/printer_model/model_tree.h"
#include "coop/text/utf8_codec.h"

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <map>
#include <new>
#include <string_view>
#include <utility>
#include <vector>

namespace coop::printer_model {
namespace {

using End = Converted::End;
using Buffer = std::vector<uint8_t>;

constexpr const wchar_t* kCfgFile = L"properties.cfg";

struct Prefix {
    const wchar_t* text;
    Role role;
};
constexpr Prefix kTexturePrefixes[] = {
    {L"diffuse_", Role::Diffuse}, {L"pbr_", Role::Pbr}, {L"normal_", Role::Normal}, {L"emissive_", Role::Emissive}};

// A texture the folder holds: a root file `<prefix><name>.png`, its name byte for byte.
struct Source {
    Role role = Role::Diffuse;
    std::wstring name;
    std::wstring rel;
};

std::wstring Lower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return s;
}

// False when `text` holds what UTF-8 cannot carry.
bool Utf8Of(const std::wstring& text, std::string& out) {
    out = coop::text::ToUtf8Exact(text);
    std::wstring back;
    return coop::text::FromUtf8Strict(out.data(), out.size(), &back) && back == text;
}

bool SourceOf(const FolderFile& file, Source& out) {
    constexpr std::wstring_view kExt = L".png";
    if (file.rel.find(L'/') != std::wstring::npos) return false;
    for (const Prefix& p : kTexturePrefixes) {
        const std::wstring_view prefix = p.text;
        if (file.rel.size() < prefix.size() + kExt.size() || file.rel.compare(0, prefix.size(), prefix) != 0 ||
            file.rel.compare(file.rel.size() - kExt.size(), kExt.size(), kExt) != 0)
            continue;
        const std::wstring named = file.path.filename().wstring();
        out.role = p.role;
        out.name = named.substr(prefix.size(), named.size() - prefix.size() - kExt.size());
        out.rel = file.rel;
        return true;
    }
    return false;
}

const FolderFile* Find(const std::vector<FolderFile>& files, const std::wstring& rel) {
    for (const FolderFile& f : files)
        if (f.rel == rel) return &f;
    return nullptr;
}

// The listed file the obj's first mtllib names, "" when it names none of the folder's.
std::wstring MtllibRel(const std::vector<FolderFile>& files, const Buffer& obj) {
    const std::string_view named =
        FirstMtllib(std::string_view(reinterpret_cast<const char*>(obj.data()), obj.size()));
    std::wstring wide;
    if (named.empty() || !coop::text::FromUtf8Strict(named.data(), named.size(), &wide)) return {};
    std::replace(wide.begin(), wide.end(), L'\\', L'/');
    wide = Lower(wide);
    return Find(files, wide) ? wide : std::wstring();
}

std::string_view TextOf(const Buffer& b) { return std::string_view(reinterpret_cast<const char*>(b.data()), b.size()); }

// The file of `parts` and the folder's textures, every side stepped down the ladder until the file and the pixel sum fit.
Refusal Build(const Model& parts, const std::vector<Source>& sources, const std::map<std::wstring, Buffer>& kept,
              const std::vector<std::string>& names, Buffer& file) {
    Refusal tooBig = Refusal::TooLarge;
    for (const uint32_t side : kSideLadder) {
        Model model = parts;
        uint64_t pixels = 0, stored = 0;
        bool fits = true;
        for (size_t i = 0; i < sources.size(); ++i) {
            const Buffer& png = kept.at(sources[i].rel);
            Picture picture;
            if (const Refusal why = DecodePicture(png.data(), png.size(), picture); why != Refusal::None) return why;
            if (!HalveToSide(picture, side)) return Refusal::Memory;
            pixels += static_cast<uint64_t>(picture.width) * picture.height;
            if (pixels > kTextureMaxPixels) {
                tooBig = Refusal::TooManyPixels;
                fits = false;
                break;
            }
            Texture texture{sources[i].role, names[i], {}};
            if (!EncodePicture(picture, texture.png)) return Refusal::Memory;
            stored += texture.png.size();
            if (stored > kFileMaxBytes) {
                tooBig = Refusal::TooLarge;
                fits = false;
                break;
            }
            model.textures.push_back(std::move(texture));
        }
        if (!fits) continue;
        if (const Refusal why = WriteModel(model, file); why != Refusal::None) return why;
        if (file.size() <= kFileMaxBytes) return Refusal::None;
        tooBig = Refusal::TooLarge;
    }
    return tooBig;
}

Converted Refused(Refusal why) {
    Converted out;
    out.end = End::Refused;
    out.why = why;
    return out;
}

Converted Run(const ConvertOrder& order, Tree& tree) {
    std::string modelName;
    if (!Utf8Of(order.name, modelName) || CheckModelName(modelName) != Refusal::None) return Refused(Refusal::BadName);
    std::vector<FolderFile> files;
    if (!ListFolder(order.dir, order.name, files)) return Converted{};

    // A first read of the obj says which file its mtllib names, so the hashing read knows to keep it.
    const std::wstring objRel = Lower(order.name) + L".obj";
    const FolderFile* const obj = Find(files, objRel);
    if (!obj) return Converted{};
    std::wstring mtlRel;
    if (obj->size <= kObjMaxBytes) {
        Buffer head;
        FolderHash unused;
        if (!unused.Add(*obj, &head)) return Converted{};
        mtlRel = MtllibRel(files, head);
    }

    // The hashing read: the parts of the model are kept from the very bytes that are hashed.
    FolderHash hash;
    std::map<std::wstring, Buffer> kept;
    std::vector<Source> sources;
    size_t sourceBytes = 0;
    bool tooLarge = false;
    for (const FolderFile& f : files) {
        Source source;
        const bool isTexture = SourceOf(f, source);
        uint64_t bound = 0;
        if (f.rel == objRel) bound = kObjMaxBytes;
        else if (f.rel == mtlRel) bound = kMtlMaxBytes;
        else if (f.rel == kCfgFile) bound = kCfgMaxBytes;
        else if (isTexture) bound = kSourceTextureMaxBytes - sourceBytes;
        const bool wanted = isTexture || f.rel == objRel || f.rel == mtlRel || f.rel == kCfgFile;
        if (isTexture) sources.push_back(std::move(source));
        Buffer* keep = nullptr;
        if (wanted && f.size <= bound) {
            keep = &kept[f.rel];
            if (isTexture) sourceBytes += static_cast<size_t>(f.size);
        } else if (wanted) {
            tooLarge = true;
        }
        if (!hash.Add(f, keep)) return Converted{};
    }
    if (hash.Value() != order.hash) return Converted{};
    if (tooLarge) return Refused(Refusal::TooLarge);
    if (MtllibRel(files, kept[objRel]) != mtlRel) return Converted{};

    const bool hasMtl = !mtlRel.empty(), hasCfg = Find(files, kCfgFile) != nullptr;
    if (1u + (hasMtl ? 1 : 0) + (hasCfg ? 1 : 0) + sources.size() > kFileMaxEntries)
        return Refused(Refusal::TooManyEntries);
    std::vector<std::string> names(sources.size());
    for (size_t i = 0; i < sources.size(); ++i) {
        if (!Utf8Of(sources[i].name, names[i])) return Refused(Refusal::BadName);
        if (const Refusal why = CheckTextureName(names[i]); why != Refusal::None) return Refused(why);
    }

    Model parts;
    ObjText text;
    if (const Refusal why = ReadObj(TextOf(kept[objRel]), hasMtl, text); why != Refusal::None) return Refused(why);
    parts.obj = std::move(text.text);
    parts.hasMtl = hasMtl;
    if (hasMtl)
        if (const Refusal why = ReadMtl(TextOf(kept[mtlRel]), parts.mtl); why != Refusal::None) return Refused(why);
    parts.hasCfg = hasCfg;
    if (hasCfg)
        if (const Refusal why = ReadCfg(TextOf(kept[kCfgFile]), parts.cfg); why != Refusal::None) return Refused(why);

    Buffer file;
    if (const Refusal why = Build(parts, sources, kept, names, file); why != Refusal::None) return Refused(why);
    kept.clear();  // the sources' bytes go before the reader decodes the file's own
    {
        Model back;  // what a guest would refuse is refused here
        if (const Refusal why = ReadModel(file.data(), file.size(), back); why != Refusal::None) return Refused(why);
    }

    Converted out;
    out.end = End::NotWritten;
    if (!coop::net::Sha256(file.data(), file.size(), out.id)) return out;
    static const wchar_t kHex[] = L"0123456789abcdef";
    std::wstring leaf;
    for (const uint8_t byte : out.id) {
        leaf.push_back(kHex[byte >> 4]);
        leaf.push_back(kHex[byte & 15]);
    }
    const std::filesystem::path rel = std::filesystem::path(L"out") / (leaf + L".vpm");
    if (!tree.Write(rel, file)) return out;
    out.end = End::Ready;
    out.bytes = static_cast<uint32_t>(file.size());
    out.file = tree.Folder() / rel;
    return out;
}

}  // namespace

Converted Convert(const ConvertOrder& order, Tree& tree) {
    try {
        return Run(order, tree);
    } catch (const std::bad_alloc&) {
        return Refused(Refusal::Memory);
    } catch (const std::exception&) {
        return Converted{};  // the filesystem library's own: the folder could not be read
    }
}

}  // namespace coop::printer_model
