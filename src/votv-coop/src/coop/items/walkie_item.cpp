// coop/items/walkie_item.cpp -- see coop/items/walkie_item.h.

#include "coop/items/walkie_item.h"

#include "l10n/l10n.h"

#include "coop/notice/hint_feed.h"
#include "coop/player/hand_item.h"
#include "coop/player/players_registry.h"
#include "coop/text/utf8_codec.h"

#include "ue_wrap/actors/inventory.h"
#include "ue_wrap/core/asset_load.h"
#include "ue_wrap/core/fname_utils.h"
#include "ue_wrap/core/ftext_utils.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/reflection_props.h"
#include "ue_wrap/core/script_gate.h"
#include "ue_wrap/engine/data_table.h"
#include "ue_wrap/engine/engine_audio.h"
#include "ue_wrap/engine/engine_mainplayer.h"
#include "ue_wrap/facts/function_row.h"

#include <cstring>
#include <string>
#include <vector>

namespace coop::walkie_item {
namespace {

namespace DT = ue_wrap::data_table;
namespace R  = ue_wrap::reflection;
namespace SG = ue_wrap::script_gate;

UE_FACT_FN(kRowHandRmb, "walkie_item", L"prop_C", L"playerHandUse_RMB", Declared);

constexpr int kTag = 0x574C4B54;  // 'WLKT'
constexpr int32_t kPrice = 50;

struct Variant {
    const wchar_t* row;
    const wchar_t* mesh;
    const char*    name;
    const char*    about;
};
constexpr Variant kOn{L"walkie", L"/Game/Mods/VOTVCoop/walkie.walkie", L10N_MARK("Walkie-talkie"),
                      L10N_MARK("Switched on: everyone who has one switched on hears you, with no key to hold.\n"
                                "It works while the radio tower does.\n\nRMB in the hand to switch it off.")};
constexpr Variant kOff{L"walkie_off", L"/Game/Mods/VOTVCoop/walkie_off.walkie_off", L10N_MARK("Walkie-talkie (off)"),
                       L10N_MARK("Switched off: it neither sends nor hears.\n\nRMB in the hand to switch it on.")};

enum class Rows : uint8_t { Owed, Added, Refused };
Rows g_rows = Rows::Owed;
R::FName g_onName{}, g_offName{};
ue_wrap::GcPin g_propsPin, g_storePin, g_onMesh, g_offMesh;
bool g_watched = false;

// A member of a Blueprint struct by the plain part of its name ("mesh_"), or -1.
int32_t MemberOffset(void* rowStruct, const wchar_t* prefix) {
    const std::wstring p(prefix);
    for (const auto& f : R::EnumerateStructFields(rowStruct))
        if (f.name.rfind(p, 0) == 0) return f.offset;
    return -1;
}

R::FName Name(const wchar_t* s) { return ue_wrap::fname_utils::StringToFName(s); }

bool WriteText(uint8_t* at, const char* msgid) {
    const std::string line = l10n::T(msgid);
    return ue_wrap::ftext_utils::MintFText(coop::text::FromUtf8Lossy(line.data(), line.size()).c_str(), at);
}

bool WriteTexts(void* table, const Variant& v) {
    void* const rowStruct = DT::RowStruct(table);
    const int32_t name = MemberOffset(rowStruct, L"displayName_"), about = MemberOffset(rowStruct, L"description_");
    uint8_t* const row = DT::FindRow(table, Name(v.row));
    return row && name >= 0 && about >= 0 && WriteText(row + name, v.name) && WriteText(row + about, v.about);
}

// One variant's row of list_props: the cup's, a plain prop_C that is held and collected, with our mesh and words.
bool AddProp(void* table, const Variant& v, ue_wrap::GcPin& mesh, bool hidden) {
    void* const rowStruct = DT::RowStruct(table);
    const int32_t meshAt = MemberOffset(rowStruct, L"mesh_"), craftAt = MemberOffset(rowStruct, L"craftTag_"),
                  hiddenAt = MemberOffset(rowStruct, L"hidden_");
    if (meshAt < 0 || craftAt < 0 || hiddenAt < 0) return false;
    uint8_t* const row = DT::AddRow(table, Name(v.row), DT::FindRow(table, Name(L"cup")), "walkie_item: list_props");
    if (!row) return false;
    std::memset(row + craftAt, 0, sizeof(R::FString));   // the cup's scrap tag is the cup's buffer
    row[hiddenAt] = hidden ? 1 : 0;
    if (void* const asset = ue_wrap::asset_load::LoadObjectByPath(v.mesh)) {
        mesh.Pin(asset);
        std::memcpy(row + meshAt, &asset, sizeof(asset));
    } else {
        UE_LOGE("walkie_item: the mesh %ls is not there (walkie.pak missing from the mod's pak folder?); it looks like a cup", v.mesh);
    }
    return WriteTexts(table, v);
}

// The shop's row: the TV remote's place in the shop, sold as the plain class under our name, as the cup is.
bool AddStore(void* table) {
    void* const rowStruct = DT::RowStruct(table);
    const int32_t price = MemberOffset(rowStruct, L"price_"), object = MemberOffset(rowStruct, L"object_"),
                  asProp = MemberOffset(rowStruct, L"asProp_");
    const uint8_t* const cup = DT::FindRow(table, Name(L"cup"));
    if (price < 0 || object < 0 || asProp < 0 || !cup) return false;
    uint8_t* const row = DT::AddRow(table, Name(kOn.row), DT::FindRow(table, Name(L"tvremote")), "walkie_item: list_store");
    if (!row) return false;
    std::memcpy(row + price, &kPrice, sizeof(kPrice));
    std::memcpy(row + object, cup + object, sizeof(void*));
    std::memcpy(row + asProp, &g_onName, sizeof(g_onName));
    return true;
}

void AddRows() {
    if (!ue_wrap::asset_load::Available() || !ue_wrap::ftext_utils::Resolved()) return;
    void* const props = ue_wrap::asset_load::LoadObjectByPath(L"/Game/main/datatables/list_props.list_props");
    void* const store = ue_wrap::asset_load::LoadObjectByPath(L"/Game/main/datatables/list_store.list_store");
    if (!props || !store) return;
    // Rooted for the process: a table loaded a second time would come without the rows, and ours share buffers with the game's.
    g_propsPin.Pin(props);
    g_storePin.Pin(store);
    g_onName = Name(kOn.row);
    g_offName = Name(kOff.row);
    const bool ok = AddProp(props, kOn, g_onMesh, false) && AddProp(props, kOff, g_offMesh, true) && AddStore(store);
    g_rows = ok ? Rows::Added : Rows::Refused;
    if (ok)
        UE_LOGI("walkie_item: the walkie-talkie is in the item tables (mesh %s, price %d)",
                g_onMesh.Held() && g_offMesh.Held() ? "ours" : "MISSING", kPrice);
    else
        UE_LOGE("walkie_item: the item tables did not take the walkie-talkie; the radio needs none");
}

void Switch() {
    namespace INV = ue_wrap::inventory;
    void* const player = coop::players::Registry::Get().Local();
    INV::EquipRecord held;
    if (!player || !INV::ReadHeldRecord(held)) return;
    const bool wasOn = held.propName == kOn.row;
    if (!wasOn && held.propName != kOff.row) return;
    INV::EquipRecord next = held;
    next.propName = (wasOn ? kOff : kOn).row;
    next.data.names.assign(1, std::vector<std::wstring>{next.propName});   // the name the hand's actor loads
    // The hand emptied, then filled: the end of the item held blanks the slot, so the new record is written after it. Each
    // rebuild is the game's own, and the new hand item is announced as any other.
    const auto rebuild = [&](const INV::EquipRecord& rec) {
        return INV::WriteHeldRecord(rec) && ue_wrap::engine::CallMainPlayerUpdateHold(player);
    };
    if (!rebuild(INV::EquipRecord{}) || !rebuild(next)) {
        INV::WriteHeldRecord(held);
        UE_LOGW("walkie_item: the switch did not reach the hand (%ls stays)", held.propName.c_str());
        return;
    }
    static ue_wrap::GcPin s_click;
    if (!s_click.Held()) s_click.Pin(ue_wrap::asset_load::LoadObjectByPath(L"/Game/audio/sort/buttonlong10.buttonlong10"));
    if (s_click.Held()) ue_wrap::engine::PlaySound2D(player, s_click.Raw(), 0.6f, wasOn ? 0.85f : 1.15f, 0.f, false);
    coop::hint_feed::Say(wasOn ? l10n::T("Walkie-talkie switched off") : l10n::T("Walkie-talkie switched on"),
                         coop::hint_feed::Kind::Confirm);
    UE_LOGI("walkie_item: switched %s", wasOn ? "off" : "on");
}

// The press runs inside the hand item's own body and the switch destroys that actor, so it waits for the next task.
SG::Verdict OnHandRmb(const SG::Call& call) {
    if (g_rows == Rows::Added && coop::hand_item::IsLocalHandViewActor(call.object)) {
        const std::wstring held = ue_wrap::inventory::ReadHeldItemName();
        if (held == kOn.row || held == kOff.row) ue_wrap::game_thread::Post(&Switch);
    }
    return SG::Verdict::Run;
}

}  // namespace

void Install() {
    if (g_rows == Rows::Owed) AddRows();
    if (!g_watched && SG::IsInstalled()) {
        g_watched = true;
        if (!SG::WatchName(kRowHandRmb, kTag, &OnHandRmb, nullptr))
            UE_LOGE("walkie_item: the hand's right button is not watched; a walkie-talkie cannot be switched");
    }
}

bool Installed() { return g_rows == Rows::Added; }

Carried LocalCarries() {
    if (g_rows != Rows::Added) return Carried::None;
    if (ue_wrap::inventory::HasItem(g_onName)) return Carried::On;
    return ue_wrap::inventory::HasItem(g_offName) ? Carried::Off : Carried::None;
}

void OnLanguageChanged() {
    if (g_rows != Rows::Added) return;
    WriteTexts(g_propsPin.Raw(), kOn);
    WriteTexts(g_propsPin.Raw(), kOff);
}

}  // namespace coop::walkie_item
