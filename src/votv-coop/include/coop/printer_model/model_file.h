// coop/printer_model/model_file.h -- the model file (.vpm): one printer model as it crosses to a guest, in our own form.
//
// Little-endian. A header: "VPM1", u16 version, u16 count. Then `count` entries of u8 role, u8 name length, the name,
// u32 raw length, u32 packed length and the packed bytes, in this order: the obj, the mtl (0 or 1), the cfg (0 or 1),
// the textures by role and then by name without case. obj, mtl and cfg are the canonical texts of model_text and
// model_cfg, each a zlib stream, and have no name; a texture is a PNG of the pinned layout
// (coop/object_content/formats/png.h) stored as it is. One reader checks it on both sides. Pure: no engine object, any
// thread.

#pragma once

#include "coop/printer_model/model_refusal.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace coop::printer_model {

inline constexpr uint32_t kFileMaxBytes = 15u << 20;
inline constexpr uint16_t kFileVersion = 1;
inline constexpr uint32_t kFileMaxEntries = 40;
inline constexpr uint32_t kTextureMaxSide = 2048;
inline constexpr uint64_t kTextureMaxPixels = 16u * 1024u * 1024u;  // over all the textures of one model

enum class Role : uint8_t { Obj, Mtl, Cfg, Diffuse, Pbr, Normal, Emissive };

// One entry as it stands in the file.
struct Entry {
    Role role = Role::Obj;
    std::string name;            // a texture's; empty for a text
    uint32_t rawBytes = 0;       // the length the packed bytes stand for
    std::vector<uint8_t> packed;
};

struct Texture {
    Role role = Role::Diffuse;
    std::string name;            // between the file name's prefix and ".png"; may be empty
    std::vector<uint8_t> png;
};

// A model's parts, as the writer takes them and the reader hands them back.
struct Model {
    std::string obj;
    bool hasMtl = false, hasCfg = false;
    std::string mtl, cfg;
    std::vector<Texture> textures;
};

// `text` as an entry's packed bytes. False when the compression failed.
bool PackText(std::string_view text, std::vector<uint8_t>& packed);

// The header and `entries` in the order given, nothing judged but what the form itself cannot hold: over
// kFileMaxEntries, a name over 255 bytes, a length over 32 bits.
Refusal Serialize(const std::vector<Entry>& entries, std::vector<uint8_t>& out);

// The model file of `model`, its textures put in order. What a reader would refuse is not judged here: the writer's
// caller reads its own file with ReadModel before it names it.
Refusal WriteModel(const Model& model, std::vector<uint8_t>& out);

// Every rule of the file and of its parts, each length against what is left before anything is allocated. Each texture is
// decoded and its pixels thrown away. `out` is empty unless the answer is None.
Refusal ReadModel(const uint8_t* bytes, size_t len, Model& out);

}  // namespace coop::printer_model
