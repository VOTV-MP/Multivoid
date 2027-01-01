// coop/items/walkie_rows.cpp -- see coop/items/walkie_rows.h.

#include "coop/items/walkie_rows.h"

#include "l10n/l10n.h"

#include "coop/items/item_tables.h"

#include "ue_wrap/core/gc_pin.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace coop::walkie_rows {
namespace {

namespace IT = coop::item_tables;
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
    L10N_MARK("Switched on: everyone who has one switched on hears you: in Push to talk while you hold the key, in Open mic whenever you speak.\n"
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
ue_wrap::GcPin g_meshes[kCount], g_displays[kLevels];

// Only the state the shop sells is listed to the player.
IT::PropRow PropRowOf(size_t i) {
    const Row& r = kRows[i];
    return {r.name, kSource, r.mesh, r.title, r.about, i == 0};
}

}  // namespace

void Add() {
    IT::Tables t;
    if (g_rows != Rows::Owed || !IT::Open(t)) return;
    bool ok = true, whole = true;
    for (size_t i = 0; i < kCount; ++i) {
        g_names[i] = IT::Name(kRows[i].name);
        ok = ok && IT::AddProp(t, PropRowOf(i), g_meshes[i]);
        whole = whole && g_meshes[i].Raw();
    }
    ok = ok && IT::AddStore(t, PropRowOf(0), kPrice);
    for (int i = 0; i < kLevels; ++i) {
        if (void* const m = IT::LoadOurs((L"inst_walkie_lcd" + std::to_wstring(i)).c_str())) g_displays[i].Pin(m);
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
    IT::Tables t;
    if (g_rows != Rows::Added || !IT::Open(t)) return;
    for (size_t i = 0; i < kCount; ++i) IT::WriteTexts(t, PropRowOf(i));
}

}  // namespace coop::walkie_rows
