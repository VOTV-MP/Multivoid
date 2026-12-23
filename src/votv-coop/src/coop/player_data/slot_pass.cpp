// coop/player_data/slot_pass.cpp -- see coop/player_data/slot_pass.h.

#include "coop/player_data/slot_pass.h"

#include "coop/player_data/slot_lock.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cwchar>
#include <exception>
#include <mutex>
#include <set>
#include <string_view>
#include <system_error>
#include <thread>

namespace coop::player_data {

namespace {

namespace fs = std::filesystem;

PassInput g_input;  // written once, before the worker starts
Latch g_settled;
bool g_started = false;  // the worker runs, and it publishes the latch: the starting task's thread

std::mutex g_hostedMu;
std::wstring g_hosted;  // under g_hostedMu

bool SaveStands(const fs::path& savesDir, const std::wstring& slot) {
    std::error_code ec;
    return !savesDir.empty() && fs::is_regular_file(savesDir / (slot + L".sav"), ec);
}

// The slots of one folder of slots: those whose save stands here, and those with a moved copy to judge.
// A folder of profiles with no save of its name stays where it is, and is named.
std::set<std::wstring> SlotsOf(const PassInput& input, const MoveItem& item, bool name) {
    constexpr std::wstring_view kMoved = L".moved";
    std::set<std::wstring> slots;
    std::string stay;
    std::error_code ec;
    fs::directory_iterator it(item.oldPlace, ec), end;
    if (ec && ec != std::errc::no_such_file_or_directory && !input.quiet)
        UE_LOGW("player_data: %s cannot be listed (error %d) -- nothing of it is moved",
                ue_wrap::log::Text(item.oldPlace.wstring()).c_str(), ec.value());
    for (; !ec && it != end; it.increment(ec)) {
        std::error_code entry;
        if (!it->is_directory(entry)) continue;
        const std::wstring folder = it->path().filename().wstring();
        if (SaveStands(input.savesDir, folder)) {
            slots.insert(folder);
        } else if (folder.size() > kMoved.size() &&
                   folder.compare(folder.size() - kMoved.size(), kMoved.size(), kMoved) == 0) {
            slots.insert(folder.substr(0, folder.size() - kMoved.size()));
        } else if (folder.find(L".kept-") == std::wstring::npos &&
                   HoldsContent(it->path(), item.isContent) == Holds::Yes) {
            stay += (stay.empty() ? "" : ", ") + ue_wrap::log::Text(folder);
        }
    }
    if (name && !stay.empty() && !input.quiet)
        UE_LOGI("player_data: left in the mod's folder, no save of that name stands here: %s", stay.c_str());
    return slots;
}

void RunUnit(const PassInput& input, const MoveItem& item, const std::wstring& unit) {
    SlotLock lock;
    if (!lock.Acquire(input.lockScope, unit, 0)) {
        if (!input.quiet)
            UE_LOGI("player_data: '%s' is held by another game -- left for the next start",
                    ue_wrap::log::Text(unit).c_str());
        return;
    }
    const fs::path oldUnit = item.folderOfSlots ? item.oldPlace / unit : item.oldPlace;
    const fs::path newUnit = item.folderOfSlots ? item.newPlace / unit : item.newPlace;
    std::error_code ec;
    if (fs::equivalent(oldUnit, newUnit, ec)) return;  // one folder under two names
    // A save named `<unit>.moved` owns the folder of that name: it is no copy of ours.
    if (!item.folderOfSlots || !SaveStands(input.savesDir, unit + L".moved"))
        DropMovedCopy(item, oldUnit, newUnit, input.quiet);
    if (!item.folderOfSlots || SaveStands(input.savesDir, unit))
        MoveUnit(item, oldUnit, newUnit, input.seams, input.quiet);
}

void RunItem(const PassInput& input, const MoveItem& item, const std::wstring* only) {
    if (item.oldPlace.empty() || item.newPlace.empty()) return;
    std::error_code ec;
    if (fs::equivalent(item.oldPlace, item.newPlace, ec)) return;
    const std::set<std::wstring> units =
        item.folderOfSlots ? SlotsOf(input, item, !only) : std::set<std::wstring>{item.name};
    for (const std::wstring& unit : units) {
        if (only && ::_wcsicmp(unit.c_str(), only->c_str()) != 0) continue;
        // One slot's fault is not the next one's.
        try {
            RunUnit(input, item, unit);
        } catch (const std::exception& e) {
            if (!input.quiet)
                UE_LOGW("player_data: the move of '%s' threw: %s", ue_wrap::log::Text(unit).c_str(), e.what());
        }
    }
}

}  // namespace

void RunPass(const PassInput& input, Latch& latch, const std::wstring* only) {
    struct Publish {
        Latch& latch;
        ~Publish() { latch.Publish(); }
    } publish{latch};
    if (input.onOpenOnly && !only) return;
    try {
        for (const MoveItem& item : input.items) RunItem(input, item, only);
    } catch (const std::exception& e) {
        if (!input.quiet) UE_LOGW("player_data: the pass stopped: %s", e.what());
    } catch (...) {
        if (!input.quiet) UE_LOGW("player_data: the pass stopped on an unknown error");
    }
}

void StartPass(PassInput input) {
    g_input = std::move(input);
    if (g_input.dieAfter) {
        g_input.seams.after = [step = g_input.dieAfter](char done, const fs::path&) {
            if (done != step) return;
            UE_LOGW("player_data: keepid_die_after=%c -- the process ends here", step);
            ue_wrap::log::Flush();
            ::TerminateProcess(::GetCurrentProcess(), 3);
        };
    }
    try {
        std::thread([] { RunPass(g_input, g_settled); }).detach();
        g_started = true;
    } catch (const std::system_error& e) {
        UE_LOGW("player_data: the pass got no thread (%s) -- the mod's folder stays in use", e.what());
        g_settled.Publish();
    }
}

bool SlotsSettled() { return g_settled.Settled(); }

SettleOnExit::~SettleOnExit() {
    if (g_started || g_settled.Settled()) return;
    UE_LOGW("player_data: the pass was never started -- nothing was moved");
    g_settled.Publish();
}

void MoveOnOpen(const std::wstring& slot) {
    if (g_input.onOpenOnly) RunPass(g_input, g_settled, &slot);
}

void NameHostedSlot(const std::wstring& slot) {
    std::lock_guard<std::mutex> hold(g_hostedMu);
    g_hosted = slot;
}

std::wstring HostedSlot() {
    std::lock_guard<std::mutex> hold(g_hostedMu);
    return g_hosted;
}

}  // namespace coop::player_data
