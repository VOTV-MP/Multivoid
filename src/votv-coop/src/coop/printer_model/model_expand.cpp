// coop/printer_model/model_expand.cpp -- see coop/printer_model/model_expand.h.

#include "coop/printer_model/model_expand.h"

#include "coop/printer_model/model_file.h"
#include "coop/printer_model/model_png.h"
#include "coop/printer_model/model_tree.h"
#include "coop/text/utf8_codec.h"

#include <algorithm>
#include <exception>
#include <utility>
#include <vector>

namespace coop::printer_model {
namespace {

namespace fs = std::filesystem;

const wchar_t* PrefixOf(Role role) {
    switch (role) {
    case Role::Diffuse: return L"diffuse_";
    case Role::Pbr: return L"pbr_";
    case Role::Normal: return L"normal_";
    default: return L"emissive_";
    }
}

struct Out {
    std::wstring leaf;
    std::vector<uint8_t> bytes;
};

std::vector<uint8_t> BytesOf(const std::string& text) { return std::vector<uint8_t>(text.begin(), text.end()); }

// The folder's files as the model's parts make them. False when a texture could not be made again.
bool Files(const Model& model, const std::wstring& name, std::vector<Out>& out) {
    out.push_back({name + L".obj", BytesOf(model.obj)});
    if (model.hasMtl) out.push_back({L"m.mtl", BytesOf(model.mtl)});
    if (model.hasCfg) out.push_back({L"properties.cfg", BytesOf(model.cfg)});
    for (const Texture& t : model.textures) {
        std::wstring named;
        if (!coop::text::FromUtf8Strict(t.name.data(), t.name.size(), &named)) return false;
        Picture picture;
        Out file{PrefixOf(t.role) + named + L".png", {}};
        if (DecodePicture(t.png.data(), t.png.size(), picture) != Refusal::None || !EncodePicture(picture, file.bytes))
            return false;
        out.push_back(std::move(file));
    }
    return true;
}

bool Run(Tree& tree, const fs::path& file, uint32_t bytes, const coop::content_fetch::Id& id, const std::wstring& name) {
    const fs::path to = ExpandedRoot(id) / L"meshes" / L"printer" / name;
    if (tree.Exists(to)) return true;
    std::vector<uint8_t> packed;
    Model model;
    if (!tree.Read(file, bytes, packed) || ReadModel(packed.data(), packed.size(), model) != Refusal::None) return false;
    packed = {};
    std::vector<Out> files;
    if (!Files(model, name, files)) return false;
    // The temporary folder is the shorter path, so the final one is measured here.
    const size_t longest = std::max_element(files.begin(), files.end(), [](const Out& a, const Out& b) {
                               return a.leaf.size() < b.leaf.size();
                           })->leaf.size();
    if ((tree.Folder() / to).native().size() + 1 + longest > kTreeMaxPathChars) return false;
    const fs::path temp = fs::path(L"tmp") / ExpandedRoot(id);
    tree.DropFolder(temp);
    bool whole = true;
    for (const Out& f : files) whole = whole && tree.Write(temp / f.leaf, f.bytes);
    whole = whole && tree.Publish(temp, to);
    if (!whole) tree.DropFolder(temp);
    return whole;
}

}  // namespace

fs::path ExpandedRoot(const coop::content_fetch::Id& id) { return fs::path(HexName(id.data(), 16)); }

bool Expand(Tree& tree, const fs::path& file, uint32_t bytes, const coop::content_fetch::Id& id, const std::wstring& name) {
    try {
        return Run(tree, file, bytes, id, name);
    } catch (const std::exception&) {
        return false;  // no memory, or a path the library refused: the box stays
    }
}

}  // namespace coop::printer_model
