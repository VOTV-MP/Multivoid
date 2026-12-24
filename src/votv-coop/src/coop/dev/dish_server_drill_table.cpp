// coop/dev/dish_server_drill_table.cpp -- the drill's readings: see dish_server_drill_detail.h.

#include "dish_server_drill_detail.h"

#include "ue_wrap/actors/prop.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/reflection.h"
#include "ue_wrap/core/types.h"
#include "ue_wrap/desk/dish.h"
#include "ue_wrap/devices/floppy_slot.h"
#include "ue_wrap/devices/serverbox.h"
#include "ue_wrap/engine/engine.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <cwctype>

namespace coop::dev::dish_server_drill::detail {
namespace {

namespace D = ue_wrap::dish;
namespace E = ue_wrap::engine;
namespace FS = ue_wrap::floppy_slot;
namespace PR = ue_wrap::prop;
namespace R = ue_wrap::reflection;
namespace SB = ue_wrap::serverbox;

std::wstring Words(const wchar_t* fmt, ...) {
    wchar_t text[512];
    va_list args;
    va_start(args, fmt);
    _vsnwprintf_s(text, _TRUNCATE, fmt, args);
    va_end(args);
    return text;
}

// Keys are names, which compare without case, and each process keeps the casing it first met.
std::wstring Lower(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

uint64_t Hash(const std::vector<std::wstring>& keys) {
    uint64_t h = 1469598103934665603ull;  // FNV-1a
    for (const std::wstring& key : keys) {
        for (const wchar_t c : Lower(key)) h = (h ^ static_cast<uint16_t>(c)) * 1099511628211ull;
        h = (h ^ static_cast<uint16_t>(L'\n')) * 1099511628211ull;
    }
    return h;
}

long Tens(float cm) { return std::lround(cm / 10.f) * 10; }

int DishHolding(const Farm& farm, void* box) {
    for (const DishRow& d : farm.dishes)
        if (box && d.held == box) return d.index;
    return -1;
}

void AddBox(Farm& farm, void* box, int pos) {
    BoxRow row;
    row.box = box;
    row.live = box && R::IsLive(box);
    row.dish = DishHolding(farm, box);
    if (!row.live) {
        row.line = Words(L"box pos=%d live=0 cls=- key=- name=- dish=%d broken=- damaged=- minigame=- upg=- slot=- at=-",
                         pos, row.dish);
        farm.boxes.push_back(row);
        return;
    }
    row.key = PR::GetActorSaveKeyString(box);
    row.broken = SB::ReadIsBroken(box);
    SB::RepairState repair{};
    SB::ReadRepairState(box, repair);
    int32_t upgrades = -1;
    SB::ReadUpgrades(box, upgrades);
    uint64_t digest = 0;
    const bool slot = FS::ReadDigest(FS::DeviceKind::ServerBox, box, digest, FS::DigestScope::Whole);
    ue_wrap::FVector at{};
    const bool placed = E::TryGetActorLocation(box, at);
    row.line = Words(L"box pos=%d live=1 cls=%ls key=%ls name=%ls dish=%d broken=%d damaged=%d minigame=%d upg=%d",
                     pos, R::ClassNameOf(box).c_str(), row.key.c_str(), SB::ReadName(box).c_str(), row.dish,
                     row.broken ? 1 : 0, repair.damaged ? 1 : 0, repair.minigame, upgrades) +
               (slot ? Words(L" slot=%llx", digest) : std::wstring(L" slot=-")) +
               (placed ? Words(L" at=%ld,%ld,%ld", Tens(at.X), Tens(at.Y), Tens(at.Z)) : std::wstring(L" at=-"));
    farm.boxes.push_back(row);
}

bool Listed(const Farm& farm, void* box) {
    for (const BoxRow& b : farm.boxes)
        if (b.box == box) return true;
    return false;
}

void ReadDishes(Farm& farm, int count) {
    for (int i = 0; i < count; ++i) {
        DishRow row;
        std::wstring key, serverKey;
        if (void* const dish = D::DishByIndex(i)) {
            row.index = D::ReadIndex(dish);
            key = PR::GetActorSaveKeyString(dish);
            row.want = L"DISHSERVER_" + key;
            serverKey = D::ReadServerKey(dish);
            row.held = D::ReadServerBox(dish);
            if (row.held && R::IsLive(row.held)) row.box = row.held;
        }
        const std::wstring boxKey = row.box ? PR::GetActorSaveKeyString(row.box) : std::wstring(L"none");
        const bool ok = row.box && !row.want.empty() && ::_wcsicmp(boxKey.c_str(), row.want.c_str()) == 0;
        row.line = Words(L"dish i=%d index=%d key=%ls serverKey=%ls server=%ls want=%ls ok=%d", i, row.index,
                         key.empty() ? L"-" : key.c_str(), serverKey.empty() ? L"-" : serverKey.c_str(), boxKey.c_str(),
                         row.want.empty() ? L"-" : row.want.c_str(), ok ? 1 : 0);
        farm.dishes.push_back(row);
    }
}

void Sum(Farm& farm, const std::vector<void*>& servers) {
    std::vector<std::wstring> live, ordered;
    for (size_t i = 0; i < farm.boxes.size(); ++i) {
        const BoxRow& b = farm.boxes[i];
        if (i < servers.size()) ordered.push_back(b.live ? b.key : std::wstring(L"-"));
        if (!b.live) continue;
        ++farm.live;
        if (b.key.empty() || Lower(b.key) == L"none") ++farm.nokey;
        live.push_back(Lower(b.key));
    }
    std::sort(live.begin(), live.end());
    for (size_t i = 1; i < live.size(); ++i)
        if (live[i] == live[i - 1]) ++farm.dupkeys;
    farm.digest = Hash(live);
    farm.order = Hash(ordered);
    SB::Aggregates totals{};
    farm.broken = SB::ReadAggregates(totals) ? totals.brokenServers : -1;
}

}  // namespace

bool ReadersReady() {
    // Each is asked, so that each group is watched from the first call.
    bool ready = D::EnsureServerResolved();
    ready = SB::EnsureResolved() && ready;
    ready = SB::EnsureBreakResolved() && ready;
    ready = SB::EnsureRepairResolved() && ready;
    ready = FS::EnsureResolved(FS::DeviceKind::ServerBox) && ready;
    return ready;
}

bool ReadFarm(Farm& out) {
    out = Farm{};
    const int count = D::Count();
    if (count <= 0) return false;
    ReadDishes(out, count);
    std::vector<void*> servers;
    SB::ReadServerList(servers);
    out.servers = static_cast<int>(servers.size());
    for (size_t pos = 0; pos < servers.size(); ++pos) AddBox(out, servers[pos], static_cast<int>(pos));
    for (const DishRow& d : out.dishes)
        if (d.held && !Listed(out, d.held)) AddBox(out, d.held, -1);
    Sum(out, servers);
    return true;
}

void PrintTable(const char* name, const Farm& farm) {
    for (const BoxRow& b : farm.boxes) UE_LOGI("dish_server_drill: TABLE %hs %ls", name, b.line.c_str());
    for (const DishRow& d : farm.dishes) UE_LOGI("dish_server_drill: TABLE %hs %ls", name, d.line.c_str());
    UE_LOGI("dish_server_drill: TABLE %hs sum servers=%d live=%d dishes=%d nokey=%d dupkeys=%d digest=%llx "
            "order=%llx broken=%d",
            name, farm.servers, farm.live, static_cast<int>(farm.dishes.size()), farm.nokey, farm.dupkeys, farm.digest,
            farm.order, farm.broken);
}

std::string SumWords(const Farm& farm) {
    char text[96];
    std::snprintf(text, sizeof text, "digest=%llx order=%llx broken=%d", farm.digest, farm.order, farm.broken);
    return text;
}

std::wstring RowsOfDish(const Farm& farm, size_t dish) {
    if (dish >= farm.dishes.size()) return std::wstring();
    const DishRow& d = farm.dishes[dish];
    std::wstring rows = d.line;
    for (const BoxRow& b : farm.boxes)
        if ((d.index >= 0 && b.dish == d.index) || (b.live && ::_wcsicmp(b.key.c_str(), d.want.c_str()) == 0))
            rows += L"\n" + b.line;
    return rows;
}

void* BoxByKey(const Farm& farm, const std::string& key) {
    for (const BoxRow& b : farm.boxes)
        if (b.live && ::_stricmp(Narrow(b.key).c_str(), key.c_str()) == 0) return b.box;
    return nullptr;
}

void* BoxOfDish(const Farm& farm, size_t dish, const char*& route) {
    route = "none";
    if (dish >= farm.dishes.size()) return nullptr;
    if (void* const box = farm.dishes[dish].box) {
        route = "dish.server";
        return box;
    }
    void* const box = BoxByKey(farm, Narrow(farm.dishes[dish].want));
    if (box) route = "the dish's key";
    return box;
}

std::string Narrow(const std::wstring& text) {
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0, nullptr,
                                        nullptr);
    std::string out(n > 0 ? static_cast<size_t>(n) : 0, '\0');
    if (n > 0)
        ::WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}

}  // namespace coop::dev::dish_server_drill::detail
