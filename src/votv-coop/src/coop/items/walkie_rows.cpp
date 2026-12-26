// coop/items/walkie_rows.cpp -- see coop/items/walkie_rows.h.

#include "coop/items/walkie_rows.h"

#include "l10n/l10n.h"

#include "coop/text/utf8_codec.h"

#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/engine/data_table.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace coop::walkie_rows {
namespace {

namespace DT = ue_wrap::data_table;
namespace R  = ue_wrap::reflection;

constexpr int32_t kPrice = 50;
constexpr const wchar_t* kSource = L"scuba_t";   // the game's row of kClass, in both tables
constexpr int kLevels = 5;                       // the gauge: empty, and one to four bars

struct Row {
    const wchar_t* name;
    State          state;
    const wchar_t* mesh;
    const char*    title;
    const char*    about;
};
constexpr const char* kOnTitle = L10N_MARK("Walkie-talkie");
constexpr const char* kOnAbout =
    L10N_MARK("Switched on: everyone who has one switched on hears you, with no key to hold.\n"
              "It works while the radio tower does, on one battery or accumulator, which lasts for days.\n\n"
              "RMB in the hand to switch it off, LMB to take the battery out.");
constexpr const char* kOffTitle = L10N_MARK("Walkie-talkie (off)");
constexpr const char* kOffAbout = L10N_MARK("Switched off: it neither sends nor hears, and spends no charge.\n\n"
                                            "RMB in the hand to switch it on, LMB to take the battery out.");
constexpr const char* kOpenTitle = L10N_MARK("Walkie-talkie (open)");
constexpr const char* kOpenAbout = L10N_MARK("Its battery bay is open.\n\n"
                                             "RMB in the hand to close it and switch it on, LMB to take the battery out.");
constexpr Row kRows[kCount] = {
    {L"walkie", {Cell::Battery, Look::On}, L"walkie", kOnTitle, kOnAbout},
    {L"walkie_off", {Cell::Battery, Look::Off}, L"walkie_off", kOffTitle, kOffAbout},
    {L"walkie_open", {Cell::Battery, Look::Open}, L"walkie_open", kOpenTitle, kOpenAbout},
    {L"walkie_acc", {Cell::Accumulator, Look::On}, L"walkie", kOnTitle, kOnAbout},
    {L"walkie_acc_off", {Cell::Accumulator, Look::Off}, L"walkie_off", kOffTitle, kOffAbout},
    {L"walkie_acc_open", {Cell::Accumulator, Look::Open}, L"walkie_open_acc", kOpenTitle, kOpenAbout},
    {L"walkie_empty", {Cell::None, Look::Open}, L"walkie_empty", L10N_MARK("Walkie-talkie (no battery)"),
     L10N_MARK("It works on one battery or accumulator.\n\nLMB in the hand to put in the one with the most charge that you carry.")},
};

enum class Rows : uint8_t { Owed, Added, Refused };
Rows g_rows = Rows::Owed;
R::FName g_names[kCount]{};
ue_wrap::GcPin g_propsPin, g_storePin, g_meshes[kCount], g_displays[kLevels];

// A member of a Blueprint struct by the plain part of its name ("mesh_"), or -1.
int32_t MemberOffset(void* rowStruct, const wchar_t* prefix) {
    const std::wstring p(prefix);
    for (const auto& f : R::EnumerateStructFields(rowStruct))
        if (f.name.rfind(p, 0) == 0) return f.offset;
    return -1;
}

R::FName Name(const wchar_t* s) { return ue_wrap::fname_utils::StringToFName(s); }

void* Load(const std::wstring& asset) {
    return ue_wrap::asset_load::LoadObjectByPath((L"/Game/Mods/VOTVCoop/" + asset + L"." + asset).c_str());
}

bool WriteText(uint8_t* at, const char* msgid) {
    const std::string line = l10n::T(msgid);
    return ue_wrap::ftext_utils::MintFText(coop::text::FromUtf8Lossy(line.data(), line.size()).c_str(), at);
}

bool WriteTexts(void* table, size_t i) {
    void* const rowStruct = DT::RowStruct(table);
    const int32_t title = MemberOffset(rowStruct, L"displayName_"), about = MemberOffset(rowStruct, L"description_");
    uint8_t* const row = DT::FindRow(table, g_names[i]);
    return row && title >= 0 && about >= 0 && WriteText(row + title, kRows[i].title) && WriteText(row + about, kRows[i].about);
}

// One state's row of list_props: the source's, with our mesh and words. Only the state the shop sells is listed to the player.
bool AddProp(void* table, size_t i, bool& ours) {
    void* const rowStruct = DT::RowStruct(table);
    const int32_t meshAt = MemberOffset(rowStruct, L"mesh_"), craftAt = MemberOffset(rowStruct, L"craftTag_"),
                  hiddenAt = MemberOffset(rowStruct, L"hidden_");
    if (meshAt < 0 || craftAt < 0 || hiddenAt < 0) return false;
    uint8_t* const row = DT::AddRow(table, g_names[i], DT::FindRow(table, Name(kSource)), "walkie_rows: list_props");
    if (!row) return false;
    std::memset(row + craftAt, 0, sizeof(R::FString));   // the source's scrap tag is the source's buffer
    row[hiddenAt] = i == 0 ? 0 : 1;
    if (void* const asset = Load(kRows[i].mesh)) {
        g_meshes[i].Pin(asset);
        std::memcpy(row + meshAt, &asset, sizeof(asset));
    } else {
        ours = false;
        UE_LOGE("walkie_rows: the mesh %ls is not there (walkie.pak missing from the mod's pak folder?)", kRows[i].mesh);
    }
    return WriteTexts(table, i);
}

// The shop's row: the TV remote's place in the shop, sold as the source's class under our name.
bool AddStore(void* table) {
    void* const rowStruct = DT::RowStruct(table);
    const int32_t price = MemberOffset(rowStruct, L"price_"), object = MemberOffset(rowStruct, L"object_"),
                  asProp = MemberOffset(rowStruct, L"asProp_");
    const uint8_t* const source = DT::FindRow(table, Name(kSource));
    if (price < 0 || object < 0 || asProp < 0 || !source) return false;
    uint8_t* const row = DT::AddRow(table, g_names[0], DT::FindRow(table, Name(L"tvremote")), "walkie_rows: list_store");
    if (!row) return false;
    std::memcpy(row + price, &kPrice, sizeof(kPrice));
    std::memcpy(row + object, source + object, sizeof(void*));
    std::memcpy(row + asProp, &g_names[0], sizeof(g_names[0]));
    return true;
}

}  // namespace

void Add() {
    if (g_rows != Rows::Owed || !ue_wrap::asset_load::Available() || !ue_wrap::ftext_utils::Resolved()) return;
    void* const props = ue_wrap::asset_load::LoadObjectByPath(L"/Game/main/datatables/list_props.list_props");
    void* const store = ue_wrap::asset_load::LoadObjectByPath(L"/Game/main/datatables/list_store.list_store");
    if (!props || !store) return;
    // Rooted for the process: a table loaded a second time would come without the rows, and ours share buffers with the game's.
    g_propsPin.Pin(props);
    g_storePin.Pin(store);
    bool ok = true, whole = true;
    for (size_t i = 0; i < kCount; ++i) {
        g_names[i] = Name(kRows[i].name);
        ok = ok && AddProp(props, i, whole);
    }
    ok = ok && AddStore(store);
    for (int i = 0; i < kLevels; ++i) {
        if (void* const m = Load(L"inst_walkie_lcd" + std::to_wstring(i))) g_displays[i].Pin(m);
        else whole = false;
    }
    g_rows = ok ? Rows::Added : Rows::Refused;
    if (ok)
        UE_LOGI("walkie_rows: the walkie-talkie is in the item tables (%zu states, assets %s, price %d)", kCount,
                whole ? "ours" : "MISSING", kPrice);
    else
        UE_LOGE("walkie_rows: the item tables did not take the walkie-talkie; the radio needs none");
}

bool Added() { return g_rows == Rows::Added; }

const R::FName* Names() { return g_names; }
State StateAt(size_t index) { return kRows[index].state; }

const wchar_t* NameOf(State s) {
    for (const Row& r : kRows)
        if (r.state == s || (s.cell == Cell::None && r.state.cell == Cell::None)) return r.name;
    return kRows[0].name;
}

bool StateOf(std::wstring_view name, State& out) {
    for (const Row& r : kRows) {
        if (name != r.name) continue;
        out = r.state;
        return true;
    }
    return false;
}

void* Display(float charge) {
    const int level = std::clamp(static_cast<int>(std::ceil(charge * (kLevels - 1) / kFull)), 0, kLevels - 1);
    return g_displays[level].Raw();
}

void RewriteTexts() {
    if (g_rows != Rows::Added) return;
    for (size_t i = 0; i < kCount; ++i) WriteTexts(g_propsPin.Raw(), i);
}

}  // namespace coop::walkie_rows
