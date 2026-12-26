// coop/items/item_tables.cpp -- see coop/items/item_tables.h.

#include "coop/items/item_tables.h"

#include "l10n/l10n.h"

#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/data_table.h"

#include <cstring>
#include <string>

namespace coop::item_tables {
namespace {

namespace DT = ue_wrap::data_table;
namespace R  = ue_wrap::reflection;

ue_wrap::GcPin g_props, g_store;

// A member of a Blueprint struct by the plain part of its name ("mesh_"), or -1.
int32_t MemberOffset(void* rowStruct, const wchar_t* prefix) {
    const std::wstring p(prefix);
    for (const auto& f : R::EnumerateStructFields(rowStruct))
        if (f.name.rfind(p, 0) == 0) return f.offset;
    return -1;
}

bool WriteText(uint8_t* at, const char* msgid) {
    const std::string line = l10n::T(msgid);
    return ue_wrap::ftext_utils::MintFText(coop::text::FromUtf8Lossy(line.data(), line.size()).c_str(), at);
}

}  // namespace

R::FName Name(const wchar_t* s) { return ue_wrap::fname_utils::StringToFName(s); }

void* LoadOurs(const wchar_t* asset) {
    const std::wstring name(asset);
    return ue_wrap::asset_load::LoadObjectByPath((L"/Game/Mods/VOTVCoop/" + name + L"." + name).c_str());
}

bool Open(Tables& out) {
    if (!ue_wrap::asset_load::Available() || !ue_wrap::ftext_utils::Resolved()) return false;
    void* const props = ue_wrap::asset_load::LoadObjectByPath(L"/Game/main/datatables/list_props.list_props");
    void* const store = ue_wrap::asset_load::LoadObjectByPath(L"/Game/main/datatables/list_store.list_store");
    if (!props || !store) return false;
    // Rooted for the process: a table loaded a second time would come without our rows, and ours share buffers with the game's.
    if (!g_props.Raw()) g_props.Pin(props);
    if (!g_store.Raw()) g_store.Pin(store);
    out = {props, store};
    return true;
}

bool WriteTexts(const Tables& t, const PropRow& r) {
    void* const rowStruct = DT::RowStruct(t.props);
    const int32_t title = MemberOffset(rowStruct, L"displayName_"), about = MemberOffset(rowStruct, L"description_");
    uint8_t* const row = DT::FindRow(t.props, Name(r.name));
    return row && title >= 0 && about >= 0 && WriteText(row + title, r.title) && WriteText(row + about, r.about);
}

bool AddProp(const Tables& t, const PropRow& r, ue_wrap::GcPin& mesh) {
    void* const rowStruct = DT::RowStruct(t.props);
    const int32_t meshAt = MemberOffset(rowStruct, L"mesh_"), craftAt = MemberOffset(rowStruct, L"craftTag_"),
                  hiddenAt = MemberOffset(rowStruct, L"hidden_"), volumeAt = MemberOffset(rowStruct, L"volumeMultiply_");
    if (meshAt < 0 || craftAt < 0 || hiddenAt < 0 || volumeAt < 0) return false;
    uint8_t* const row = DT::AddRow(t.props, Name(r.name), DT::FindRow(t.props, Name(r.source)), "item_tables: list_props");
    if (!row) return false;
    std::memset(row + craftAt, 0, sizeof(R::FString));   // the source's scrap tag is the source's buffer
    row[hiddenAt] = r.listed ? 0 : 1;
    std::memcpy(row + volumeAt, &r.volume, sizeof(r.volume));
    if (void* const asset = LoadOurs(r.mesh)) {
        mesh.Pin(asset);
        std::memcpy(row + meshAt, &asset, sizeof(asset));
    } else {
        UE_LOGE("item_tables: the mesh %ls is not there (one of our paks missing from the mod's pak folder?)", r.mesh);
    }
    return WriteTexts(t, r);
}

bool AddStore(const Tables& t, const PropRow& r, int32_t cost) {
    void* const rowStruct = DT::RowStruct(t.store);
    void* const propStruct = DT::RowStruct(t.props);
    const int32_t price = MemberOffset(rowStruct, L"price_"), object = MemberOffset(rowStruct, L"object_"),
                  asProp = MemberOffset(rowStruct, L"asProp_"), cls = MemberOffset(propStruct, L"spawnAsObject_");
    const uint8_t* const source = DT::FindRow(t.props, Name(r.source));
    if (price < 0 || object < 0 || asProp < 0 || cls < 0 || !source) return false;
    const R::FName name = Name(r.name);
    uint8_t* const row = DT::AddRow(t.store, name, DT::FindRow(t.store, Name(L"tvremote")), "item_tables: list_store");
    if (!row) return false;
    std::memcpy(row + price, &cost, sizeof(cost));
    std::memcpy(row + object, source + cls, sizeof(void*));
    std::memcpy(row + asProp, &name, sizeof(name));
    return true;
}

}  // namespace coop::item_tables
