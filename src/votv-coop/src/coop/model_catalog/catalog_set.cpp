// coop/model_catalog/catalog_set.cpp -- the shown set: the kept lists read, the site asked once a day, and what is kept
// written. The state is the game thread's; reading, asking and parsing run on the catalog's main thread.

#include "coop/model_catalog/model_catalog.h"

#include "catalog_address.h"
#include "catalog_fetch.h"
#include "catalog_list.h"
#include "parts.h"

#include "coop/catalog_cache/catalog_cache.h"
#include "coop/dev/catalog_red.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <utility>

namespace coop::model_catalog {
namespace {

namespace cache = coop::catalog_cache;

constexpr cache::ListFile kFiles[lists::kSets] = {cache::ListFile::Models, cache::ListFile::Tags,
                                                  cache::ListFile::Versions};
constexpr int kListMs = 30000;
constexpr size_t kStateMax = 1024;

// Game thread.
std::shared_ptr<const List> g_list;
std::string g_day;
ListState g_state = ListState::None;
bool g_asking = false;

std::string Today() {
    SYSTEMTIME t = {};
    ::GetLocalTime(&t);
    char day[16] = {};
    std::snprintf(day, sizeof(day), "%04u-%02u-%02u", t.wYear, t.wMonth, t.wDay);
    return day;
}

// The whole kept set: the day it was taken, an ETag and a body for each list.
struct KeptSet {
    bool whole = false;
    std::string day;
    std::array<std::string, lists::kSets> etags;
    lists::Bodies bodies;
    lists::Parsed parsed;
};

void DropKept() {
    cache::DropList(cache::ListFile::State);
    for (const cache::ListFile file : kFiles) cache::DropList(file);
}

// `list.state` is the day and the three ETags, a line each. A set that does not parse is deleted whole.
KeptSet ReadKept() {
    KeptSet kept;
    std::string state;
    if (!cache::ReadList(cache::ListFile::State, kStateMax, state)) return kept;
    std::array<std::string, lists::kSets + 1> lines;
    size_t at = 0;
    bool ok = true;
    for (std::string& line : lines) {
        const size_t end = state.find('\n', at);
        ok = ok && end != std::string::npos;
        if (!ok) break;
        line = state.substr(at, end - at);
        at = end + 1;
    }
    for (size_t i = 0; ok && i < lists::kSets; ++i)
        ok = cache::ReadList(kFiles[i], lists::kBytesMax[i], kept.bodies[i]);
    if (ok) kept.parsed = lists::Parse(kept.bodies);
    if (!ok || !kept.parsed.list) {
        DropKept();
        return kept;
    }
    kept.whole = true;
    kept.day = lines[0];
    std::copy(lines.begin() + 1, lines.end(), kept.etags.begin());
    return kept;
}

// The state is written last, and only when every list it speaks of was: without it the next run asks without ETags.
void WriteKept(const std::array<fetch::Reply, lists::kSets>& replies, const std::string& day,
               std::array<std::string, lists::kSets> etags) {
    cache::DropList(cache::ListFile::State);
    for (size_t i = 0; i < lists::kSets; ++i) {
        if (replies[i].got != fetch::Got::Ok) continue;
        if (!cache::KeepList(kFiles[i], replies[i].body)) return;
        etags[i] = replies[i].etag;
    }
    cache::KeepList(cache::ListFile::State, day + "\n" + etags[0] + "\n" + etags[1] + "\n" + etags[2] + "\n");
}

void Show(std::shared_ptr<const List> list, std::string day, ListState state, bool last) {
    ue_wrap::game_thread::Post([list = std::move(list), day = std::move(day), state, last] {
        if (list) {
            g_list = list;
            g_day = day;
        }
        g_state = state;
        if (last) g_asking = false;
        parts::NotifyChanged();
    });
}

void SayLeftOut(const lists::Parsed& parsed) {
    if (parsed.leftOut) UE_LOGW("model_catalog: %u entries of the list break a rule and are left out", parsed.leftOut);
}

// The catalog's main thread.
void Ask(bool shown, const std::string& shownDay) {
    KeptSet kept = ReadKept();
    const std::string today = Today();
    if (!shown && kept.whole) {
        SayLeftOut(kept.parsed);
        const bool fresh = kept.day == today;
        Show(kept.parsed.list, kept.day, fresh ? ListState::Ready : ListState::Loading, fresh);
        if (fresh) return;
        shown = true;
    } else if (shown && shownDay == today) {
        Show(nullptr, std::string(), ListState::Ready, true);
        return;
    }
    std::array<fetch::Reply, lists::kSets> replies;
    for (size_t i = 0; i < lists::kSets; ++i) {
        replies[i] = fetch::Get(address::ListUrl(address::Base(), kFiles[i]), {kListMs, lists::kBytesMax[i], true},
                                kept.whole ? kept.etags[i] : std::string(), nullptr);
        if (replies[i].got == fetch::Got::Ok || replies[i].got == fetch::Got::NotModified) continue;
        if (!kept.whole || !coop::dev::catalog_red::Is(coop::dev::catalog_red::Arm::SplitSet)) break;
        replies[i].got = fetch::Got::NotModified;   // the red: the lists that came are taken beside an older one
    }
    if (fetch::Stopping()) return;   // the process is ending: nothing more is said or posted
    lists::Bodies taken;
    lists::Parsed parsed;
    if (!lists::Take(replies, kept.whole ? &kept.bodies : nullptr, taken, parsed)) {
        UE_LOGW("model_catalog: no new set of lists (%s)", parsed.why);
        Show(nullptr, std::string(), shown ? ListState::Kept : ListState::Failed, true);
        return;
    }
    SayLeftOut(parsed);
    WriteKept(replies, today, kept.etags);
    UE_LOGI("model_catalog: a set of %zu models", parsed.list->size());
    Show(parsed.list, today, ListState::Ready, true);
}

}  // namespace

void parts::AskList(bool stale) {
    if (g_asking || (!stale && g_state == ListState::Ready && g_day == Today())) return;
    g_asking = true;
    g_state = ListState::Loading;
    fetch::Post(fetch::Line::Main, [shown = g_list != nullptr, day = stale ? std::string() : g_day] {
        try {
            Ask(shown, day);
        } catch (const std::exception& e) {   // short of memory: the wait ends, and the lists can be asked again
            UE_LOGE("model_catalog: the lists were not read (%s)", e.what());
            Show(nullptr, std::string(), shown ? ListState::Kept : ListState::Failed, true);
        }
    });
}

const Entry* parts::FindEntry(const std::string& name) {
    if (!g_list) return nullptr;
    const auto it = std::lower_bound(g_list->begin(), g_list->end(), name,
                                     [](const Entry& entry, const std::string& n) { return entry.name < n; });
    return it != g_list->end() && it->name == name ? &*it : nullptr;
}

std::shared_ptr<const List> Current() { return g_list; }

bool OnThisPc() {
    address::ReadBase();
    return !address::Base().empty();
}

Status Now() { return Status{g_state, g_day, fetch::Refusing()}; }

}  // namespace coop::model_catalog
