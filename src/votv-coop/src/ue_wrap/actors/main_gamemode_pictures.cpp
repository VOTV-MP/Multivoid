// ue_wrap/actors/main_gamemode_pictures.cpp -- see ue_wrap/actors/main_gamemode_pictures.h.

#include "ue_wrap/actors/main_gamemode_pictures.h"

#include "ue_wrap/core/field_io.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/world/world_singleton.h"

#include <cstring>

namespace ue_wrap::main_gamemode_pictures {
namespace {

namespace R = reflection;
namespace FIO = field_io;

// The row the importAssets watch of the picture store registers on; it is the fingerprint table's.
UE_FACT_FN(kRowImportAssets, "custom_picture", L"mainGamemode_C", L"importAssets", Declared);

struct Pair {
    R::InstanceOffset textures;
    R::InstanceOffset names;
};

#define PAIR(tex, names) {R::InstanceOffset(tex), R::InstanceOffset(names)}
Pair g_pairs[kListCount] = {
    PAIR(L"posters", L"filenames_posters"), PAIR(L"rugs", L"filenames_rugs"),     PAIR(L"flags", L"filenames_flags"),
    PAIR(L"pics_H", L"filenames_picsH"),    PAIR(L"pics_S", L"filenames_picsS"),   PAIR(L"pics_v", L"filenames_picsV"),
    PAIR(L"pics_t", L"filenames_picsT"),
};
#undef PAIR

// A list's two arrays on the live gamemode: the gamemode and the two array offsets. False when any is absent.
struct Arrays {
    void* gm = nullptr;
    int32_t textures = -1;
    int32_t names = -1;
};

bool Resolve(List list, Arrays& out) {
    const size_t i = static_cast<size_t>(list);
    if (i >= kListCount) return false;
    out.gm = world_singleton::Gamemode();
    if (!out.gm) return false;
    out.textures = g_pairs[i].textures.Of(out.gm);
    out.names = g_pairs[i].names.Of(out.gm);
    return out.textures >= 0 && out.names >= 0;
}

FIO::TArrayView* ViewAt(void* gm, int32_t off) {
    return reinterpret_cast<FIO::TArrayView*>(static_cast<uint8_t*>(gm) + off);
}

}  // namespace

bool CountsOf(List list, Counts& out) {
    out = Counts{};
    Arrays a;
    if (!Resolve(list, a)) return false;
    out.textures = ViewAt(a.gm, a.textures)->num;
    out.names = ViewAt(a.gm, a.names)->num;
    return true;
}

int32_t FindName(List list, R::FName name) {
    Arrays a;
    if (!Resolve(list, a)) return -1;
    return FIO::FindInArrayField(a.gm, a.names, &name, static_cast<int32_t>(sizeof(name)));
}

void* TextureOf(List list, R::FName name) {
    Arrays a;
    if (!Resolve(list, a)) return nullptr;
    const int32_t i = FIO::FindInArrayField(a.gm, a.names, &name, static_cast<int32_t>(sizeof(name)));
    const FIO::TArrayView* const textures = ViewAt(a.gm, a.textures);
    if (i < 0 || i >= textures->num || !textures->data) return nullptr;
    void* texture = nullptr;
    std::memcpy(&texture, textures->data + static_cast<size_t>(i) * sizeof(texture), sizeof(texture));
    return texture && R::IsLive(texture) ? texture : nullptr;
}

bool Append(List list, void* texture, R::FName name) {
    Arrays a;
    if (!texture || !Resolve(list, a)) return false;
    if (ViewAt(a.gm, a.textures)->num != ViewAt(a.gm, a.names)->num) return false;
    if (!FIO::AppendToArrayField(a.gm, a.textures, &texture, static_cast<int32_t>(sizeof(texture)))) return false;
    if (FIO::AppendToArrayField(a.gm, a.names, &name, static_cast<int32_t>(sizeof(name)))) return true;
    // The name did not land: give the texture's slot back, so the two arrays stay one list. A pointer element needs
    // no destructor, and the buffer keeps its capacity.
    ViewAt(a.gm, a.textures)->num -= 1;
    return false;
}

bool Remove(List list, R::FName name) {
    Arrays a;
    if (!Resolve(list, a)) return false;
    if (ViewAt(a.gm, a.textures)->num != ViewAt(a.gm, a.names)->num) return false;
    const int32_t i = FIO::FindInArrayField(a.gm, a.names, &name, static_cast<int32_t>(sizeof(name)));
    if (i < 0) return false;
    // Both arrays hold plain elements and agree in length, so the second removal cannot fail where the first did not.
    return FIO::RemoveAtArrayField(a.gm, a.textures, i, static_cast<int32_t>(sizeof(void*))) &&
           FIO::RemoveAtArrayField(a.gm, a.names, i, static_cast<int32_t>(sizeof(name)));
}

const facts::Function& ImportAssetsRow() { return kRowImportAssets; }

}  // namespace ue_wrap::main_gamemode_pictures
