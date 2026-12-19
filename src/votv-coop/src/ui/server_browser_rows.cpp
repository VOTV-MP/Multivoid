// ui/server_browser_rows.cpp -- the server list's model: the fetched lobbies, their order, the search, the include boxes, the
// sort and the pick (the header states the invariants). No widget is touched here.

#include "ui/server_browser_rows.h"

#include "coop/net/master_slots.h"       // which master the rows on screen belong to
#include "coop/session/session_manager.h"
#include "coop/text/case_fold.h"
#include "coop/text/utf8_codec.h"
#include "ui/server_browser_filter.h"   // which lobbies the include boxes leave out
#include "ue_wrap/core/log.h"

#include <windows.h>   // GetTickCount64 -- how long ago the rows we hold were fetched

#include <algorithm>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ui::server_browser_rows {
namespace {

namespace sm = coop::session_manager;
using Row = coop::net::lobby::LobbyRow;

// ---- state (game thread only) ----
std::vector<Row>         g_all;     // the list as the client sorted it, whole
std::vector<std::string> g_order;   // every lobby id of g_all, in the order the player sees them
std::vector<Row>         g_view;    // the rows shown: g_order after the search and the include boxes, cut at kMaxRows
std::string              g_search;
std::u32string           g_searchFold;
Sort                     g_sort;
// The master's find, as the screen handed it over: what the status says, and the lobby ids whose players matched.
coop::net::lobby_find::Result   g_find;
std::unordered_set<std::string> g_findHits;
std::string              g_selectedId;
int                      g_matching = 0;
int                      g_hidden   = 0;
uint64_t                 g_stamp        = 1;
uint64_t                 g_lastRowsGen  = 0;   // the fetch generation last PAINTED
uint64_t                 g_fetchedAtMs  = 0;   // when the rows we hold were fetched, in local ticks
uint64_t                 g_lastDataGen  = 0;   // the DATA generation the stamp above was taken at
// The master slot the rows on screen came from. An id is unique on one master only, so the order and the pick are dropped the
// moment the chosen slot changes.
int  g_rowsSlot = -1;
// A Refresh asks for the sort to be applied again, and what it fetches is the data that sort is for: the request stays until
// that data arrives.
bool g_sortOnData = false;

// Lower-cased by the build's own fold, so a Cyrillic or Greek name matches its other case (the nickname arbiter's rule).
std::u32string Fold(const std::string& utf8) {
    std::u32string out;
    const std::wstring w = coop::text::FromUtf8Lossy(utf8.data(), utf8.size());
    for (size_t i = 0; i < w.size();) {
        uint32_t cp = 0;
        const size_t units = coop::text::DecodeCodepoint(w, i, &cp);
        out.push_back(coop::text::CaseFold(cp));
        i += (units != 0) ? units : 1;
    }
    return out;
}

// The order invariant, watched rather than assumed: the same lobbies shown in a different order without a player's action is
// the defect. Two digests of what is shown, one over the id sequence and one over the id set, each keyed by the sort: a sort
// the player chose changes the set digest, and a sort or a Refresh resets the baseline (the designed re-order).
struct OrderDigest { uint64_t sequence = 0; uint64_t set = 0; };

OrderDigest DigestIds(const std::vector<Row>& rows, const Sort& sort) {
    OrderDigest d;
    const uint64_t key = (static_cast<uint64_t>(sort.key) << 1) | (sort.descending ? 1u : 0u);
    d.sequence = 1469598103934665603ull ^ key;
    d.set      = key * 0x9E3779B97F4A7C15ull;
    for (size_t i = 0; i < rows.size(); ++i) {
        // The set term takes no index: it is the same for the same ids in any order. Two rows with an equal id are SUMMED below,
        // since an XOR would cancel them out of the digest.
        uint64_t one = 1469598103934665603ull;
        for (unsigned char c : rows[i].lobbyId) {
            one ^= c; one *= 1099511628211ull;
            d.sequence ^= c; d.sequence *= 1099511628211ull;
        }
        d.sequence ^= 0xFF; d.sequence *= 1099511628211ull;   // separator: order matters here
        d.set += one;                                          // a sum: order does NOT matter here
    }
    return d;
}

void CheckOrderStable(bool baselineReset) {
    static OrderDigest sPrev;
    static bool sHave = false;
    const OrderDigest now = DigestIds(g_view, g_sort);
    if (!baselineReset && sHave && now.set == sPrev.set && now.sequence != sPrev.sequence) {
        UE_LOGE("server_browser_rows: THE SAME %d LOBBIES SHOWN IN A DIFFERENT ORDER WITH NO SORT OR REFRESH "
                "(set digest %016llx unchanged, sequence %016llx -> %016llx). Rows move under the player's hand and a "
                "scroll position means nothing. The order changes only on a header click or a Refresh",
                static_cast<int>(g_view.size()), static_cast<unsigned long long>(now.set),
                static_cast<unsigned long long>(sPrev.sequence), static_cast<unsigned long long>(now.sequence));
    }
    sPrev = now;
    sHave = true;
}

// The player's sort over the whole list: stable, so equal rows keep the list's own order (proof, name, id).
void SortInto(std::vector<const Row*>& rows) {
    if (g_sort.key == SortKey::List) return;
    const bool desc = g_sort.descending;
    if (g_sort.key == SortKey::Server) {
        std::vector<std::pair<std::u32string, const Row*>> keyed;
        keyed.reserve(rows.size());
        for (const Row* r : rows) keyed.emplace_back(Fold(r->name), r);
        std::stable_sort(keyed.begin(), keyed.end(), [desc](const auto& a, const auto& b) {
            return desc ? a.first > b.first : a.first < b.first;
        });
        for (size_t i = 0; i < rows.size(); ++i) rows[i] = keyed[i].second;
        return;
    }
    std::stable_sort(rows.begin(), rows.end(), [desc](const Row* a, const Row* b) {
        return desc ? a->playersCur > b->playersCur : a->playersCur < b->playersCur;
    });
}

// g_order from g_all: sorted anew when the player asked, otherwise the order kept with the lobbies that left removed and the
// ones that are new appended at the end, in the list's own order.
void Reorder(bool sortAgain) {
    std::unordered_map<std::string, const Row*> byId;
    byId.reserve(g_all.size());
    for (const Row& r : g_all) byId.emplace(r.lobbyId, &r);
    if (sortAgain || g_order.empty()) {
        std::vector<const Row*> rows;
        rows.reserve(g_all.size());
        for (const Row& r : g_all) rows.push_back(&r);
        SortInto(rows);
        g_order.clear();
        for (const Row* r : rows) g_order.push_back(r->lobbyId);
        return;
    }
    std::vector<std::string> kept;
    kept.reserve(g_all.size());
    std::unordered_map<std::string, bool> had;
    for (const std::string& id : g_order) {
        if (byId.count(id) && !had.count(id)) { kept.push_back(id); had.emplace(id, true); }
    }
    for (const Row& r : g_all)
        if (!had.count(r.lobbyId)) { kept.push_back(r.lobbyId); had.emplace(r.lobbyId, true); }
    g_order.swap(kept);
}

bool MatchesSearch(const Row& r) {
    if (g_searchFold.empty()) return true;
    return Fold(r.name).find(g_searchFold) != std::u32string::npos;
}

// A row the master's find named: a player of that lobby matches what the player asked for.
bool InFindHits(const Row& r) { return g_findHits.count(r.lobbyId) != 0; }

// g_view from g_order. Runs after every change of the list, the search, an include or the sort.
void Rebuild(bool baselineReset) {
    std::unordered_map<std::string, const Row*> byId;
    byId.reserve(g_all.size());
    for (const Row& r : g_all) byId.emplace(r.lobbyId, &r);
    g_view.clear();
    g_matching = 0;
    g_hidden   = 0;
    bool pickKept = g_selectedId.empty();
    for (const std::string& id : g_order) {
        const auto it = byId.find(id);
        if (it == byId.end()) continue;
        const Row& r = *it->second;
        if (ui::server_browser_filter::Leaves(r)) { ++g_hidden; continue; }
        if (!MatchesSearch(r) && !InFindHits(r)) continue;
        ++g_matching;
        const bool shown = static_cast<int>(g_view.size()) < kMaxRows;
        if (shown && id == g_selectedId) pickKept = true;   // a pick past the cut is not on the screen: dropped below
        if (shown) g_view.push_back(r);
    }
    // A pick the search or an include now leaves out, or whose host quit, is dropped: Join then says why it is disabled.
    if (!pickKept) g_selectedId.clear();
    if (g_matching > static_cast<int>(g_view.size())) {
        static int sLastCut = 0;
        const int cut = g_matching - static_cast<int>(g_view.size());
        if (cut != sLastCut) {
            sLastCut = cut;
            UE_LOGW("server_browser_rows: %d servers match and the table shows %d -- %d are NOT SHOWN (kMaxRows); the "
                    "status asks the player to refine the search", g_matching, static_cast<int>(g_view.size()), cut);
        }
    }
    ++g_stamp;
    CheckOrderStable(baselineReset);
}

}  // namespace

uint64_t PaintedGeneration() { return g_lastRowsGen; }

uint64_t ViewStamp() { return g_stamp; }

int Count() { return static_cast<int>(g_all.size()); }

uint64_t MsSinceFetch() {
    if (g_fetchedAtMs == 0) return 0;
    const uint64_t now = ::GetTickCount64();
    return now > g_fetchedAtMs ? now - g_fetchedAtMs : 0;
}

int AgeNowSec(const coop::net::lobby::LobbyRow& r) {
    if (g_fetchedAtMs == 0) return r.ageSec;
    return r.ageSec + static_cast<int>(MsSinceFetch() / 1000u);
}

void Update(bool resort) {
    g_lastRowsGen = sm::CopyRows(g_all);
    // One master's list at a time (lobby_client.h): a switch replaces the list whole, and the new list's ids are its master's,
    // so the order and the pick made on the old one are dropped rather than resolved against a different lobby that happens to
    // share an id. The same master's list coming back empty is no switch: the pick waits, by id, for its lobby.
    const int slot = coop::net::master_slots::SelectedIndex();
    bool slotChanged = false;
    if (slot != g_rowsSlot) {
        g_rowsSlot = slot;
        g_selectedId.clear();
        g_order.clear();
        slotChanged = true;
    }
    // A successful fetch resets the age clock; a repaint or a failed fetch does not. Keyed on the data generation, not the
    // repaint generation, which also moves on a failed attempt: a down master would otherwise re-stamp "last fetched" every 5 s
    // and the stale dim could never fire.
    const uint64_t dataGen = sm::RowsDataGeneration();
    const bool dataArrived = dataGen != g_lastDataGen || g_fetchedAtMs == 0;
    if (dataArrived) {
        g_lastDataGen = dataGen;
        g_fetchedAtMs = ::GetTickCount64();
    }
    const bool sortAgain = resort || (g_sortOnData && dataArrived) || slotChanged;
    if (g_sortOnData && dataArrived) g_sortOnData = false;
    Reorder(sortAgain);
    Rebuild(sortAgain);
}

int ShownRows() { return static_cast<int>(g_view.size()); }

const coop::net::lobby::LobbyRow& ShownAt(int i) {
    static const Row kNone;
    return (i >= 0 && i < static_cast<int>(g_view.size())) ? g_view[static_cast<size_t>(i)] : kNone;
}

const char* RowId(int i) {
    return (i >= 0 && i < static_cast<int>(g_view.size())) ? g_view[static_cast<size_t>(i)].lobbyId.c_str() : "";
}

int Matching() { return g_matching; }

int HiddenRows() { return g_hidden; }

void SetSearch(const std::string& utf8) {
    if (utf8 == g_search) return;
    g_search = utf8;
    g_searchFold = Fold(utf8);
    Rebuild(false);
}

const std::string& Search() { return g_search; }

void SetFind(const coop::net::lobby_find::Result& result) {
    if (result.state == g_find.state && result.more == g_find.more && result.ids == g_find.ids) return;
    g_find = result;
    g_findHits.clear();
    g_findHits.insert(g_find.ids.begin(), g_find.ids.end());
    Rebuild(false);
}

coop::net::lobby_find::State FindState() { return g_find.state; }

bool FindMore() { return g_find.more; }

void Forget() {
    SetFind(coop::net::lobby_find::Result{});
    SetSearch(std::string());
}

void ToggleSort(SortKey key) {
    if (key == SortKey::List) return;
    if (g_sort.key == key) {
        g_sort.descending = !g_sort.descending;
    } else {
        g_sort.key = key;
        g_sort.descending = false;
    }
    Reorder(true);
    Rebuild(true);
}

void Resort() {
    g_sortOnData = true;
    Reorder(true);
    Rebuild(true);
}

const Sort& CurrentSort() { return g_sort; }

bool Choose(const std::string& id) {
    if (id.empty() || id == g_selectedId) return false;
    for (const Row& r : g_view) {
        if (r.lobbyId != id) continue;
        g_selectedId = id;
        UE_LOGI("server_browser_rows: row selected (%s)", id.c_str());
        return true;
    }
    return false;
}


bool MovePick(int delta) {
    if (g_view.empty() || delta == 0) return false;
    int at = -1;
    for (size_t i = 0; i < g_view.size(); ++i)
        if (g_view[i].lobbyId == g_selectedId) { at = static_cast<int>(i); break; }
    int to = at < 0 ? (delta > 0 ? 0 : static_cast<int>(g_view.size()) - 1) : at + delta;
    to = (std::max)(0, (std::min)(to, static_cast<int>(g_view.size()) - 1));
    return Choose(g_view[static_cast<size_t>(to)].lobbyId);
}

const char* SelectedId() { return g_selectedId.c_str(); }

bool Selected(coop::net::lobby::LobbyRow& out) {
    if (g_selectedId.empty()) return false;
    // By id, never by index: the list is refreshed on a timer and its membership changes.
    for (const Row& r : g_all) {
        if (r.lobbyId == g_selectedId) {
            out = r;
            return true;
        }
    }
    // Picked, but the lobby is gone from the latest list (the host quit while the screen was open): dropped, so the highlight
    // stops pointing at nothing.
    g_selectedId.clear();
    return false;
}

}  // namespace ui::server_browser_rows
