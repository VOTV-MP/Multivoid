// coop/moderation/lightning_list.cpp -- see coop/moderation/lightning_list.h.

#include "coop/moderation/lightning_list.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/mod_data/data_place.h"
#include "coop/text/case_fold.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>

namespace coop::lightning_list {
namespace {

namespace fs = std::filesystem;

constexpr const char* kHead = "# Lightning the host owes, a player per line: nick, then strikes left (1 to 10).\n";

std::mutex        g_mutex;
std::vector<Owed> g_list;             // guarded by g_mutex
bool              g_unread = false;   // the file stands and did not read: it is not written over
std::atomic<uint32_t> g_revision{0};

std::u32string Folded(const std::wstring& nick) {
    std::u32string out;
    for (size_t i = 0; i < nick.size();) {
        uint32_t cp = 0;
        const size_t n = coop::text::DecodeCodepoint(nick, i, &cp);
        out.push_back(static_cast<char32_t>(coop::text::CaseFold(cp)));
        i += n ? n : 1;
    }
    return out;
}

std::vector<Owed>::iterator Find(std::vector<Owed>& list, const std::wstring& nick) {
    const std::u32string key = Folded(nick);
    return std::find_if(list.begin(), list.end(), [&](const Owed& o) { return Folded(o.nick) == key; });
}

void Put(std::vector<Owed>& list, const std::wstring& nick, int left) {
    const auto it = Find(list, nick);
    if (left <= 0) {
        if (it != list.end()) list.erase(it);
    } else if (it != list.end()) {
        it->left = left;
    } else {
        list.push_back({nick, left});
    }
}

std::string_view Trimmed(std::string_view s) {
    constexpr std::string_view kBlank = " \t\r";
    const size_t from = s.find_first_not_of(kBlank);
    return from == std::string_view::npos ? std::string_view{} : s.substr(from, s.find_last_not_of(kBlank) - from + 1);
}

fs::path ListPath() {
    const std::wstring& dir = coop::data_place::PersonalDir();
    return dir.empty() ? fs::path{} : fs::path(dir) / L"multivoid-lightning.txt";
}

// Caller holds g_mutex. A failed write leaves the list in force for this session.
void WriteLocked() {
    const fs::path path = ListPath();
    if (path.empty() || g_unread) {
        UE_LOGW("lightning_list: %s -- the list holds for this session only",
                g_unread ? "the file did not read, so it is not written over" : "the mod has no data folder");
        return;
    }
    const atomic_file::Result r =
        atomic_file::Write(path, Serialize(g_list), atomic_file::Mode::Replace, atomic_file::Sync::Cached);
    if (!r.ok())
        UE_LOGW("lightning_list: could not write '%ls' (%s) -- the list holds for this session only", path.c_str(),
                atomic_file::Describe(r).c_str());
}

}  // namespace

std::vector<Owed> Parse(std::string_view text) {
    std::vector<Owed> out;
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = Trimmed(text.substr(0, end));
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        if (line.empty() || line.front() == '#') continue;
        int left = kMost;
        const size_t gap = line.find_last_of(" \t");
        const std::string_view last = gap == std::string_view::npos ? std::string_view{} : line.substr(gap + 1);
        if (!last.empty() && last.find_first_not_of("0123456789") == std::string_view::npos) {
            left = 0;
            for (const char c : last) left = std::min(kMost, left * 10 + (c - '0'));
            line = Trimmed(line.substr(0, gap));
        }
        const std::string nick = coop::text::SanitizeUtf8(line.data(), line.size());
        Put(out, coop::text::FromUtf8Lossy(nick.c_str()), left);
    }
    return out;
}

std::string Serialize(const std::vector<Owed>& list) {
    std::string out = kHead;
    for (const Owed& o : list) out += coop::text::ToUtf8(o.nick) + ' ' + std::to_string(o.left) + '\n';
    return out;
}

void Load() {
    const fs::path path = ListPath();
    size_t owed = 0;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_list.clear();
        g_unread = false;
        std::error_code ec;
        if (!path.empty() && fs::exists(path, ec)) {
            std::ifstream in(path, std::ios::binary);
            const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            g_unread = !in.is_open() || in.bad();
            if (g_unread) UE_LOGW("lightning_list: '%ls' did not read -- nobody is owed lightning", path.c_str());
            else g_list = Parse(text);
        }
        owed = g_list.size();
    }
    g_revision.fetch_add(1, std::memory_order_acq_rel);
    if (owed) UE_LOGI("lightning_list: %zu player(s) owed lightning in %ls", owed, path.c_str());
}

int LeftFor(const std::wstring& nick) {
    std::lock_guard<std::mutex> lk(g_mutex);
    if (g_list.empty() || nick.empty()) return 0;
    const auto it = Find(g_list, nick);
    return it == g_list.end() ? 0 : it->left;
}

void Set(const std::wstring& nick, int left) {
    if (nick.empty()) return;
    left = std::clamp(left, 0, kMost);
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        const auto it = Find(g_list, nick);
        if ((it == g_list.end() ? 0 : it->left) == left) return;
        Put(g_list, nick, left);
        WriteLocked();
    }
    g_revision.fetch_add(1, std::memory_order_acq_rel);
}

uint32_t Revision() { return g_revision.load(std::memory_order_acquire); }

std::wstring FilePath() { return ListPath().native(); }

}  // namespace coop::lightning_list
