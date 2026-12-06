// coop/content_policy/transfer_hud.cpp -- see coop/content_policy/transfer_hud.h.

#include "coop/content_policy/transfer_hud.h"

#include "coop/content_policy/offer.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>

namespace coop::content_policy::transfer_hud {
namespace {

std::mutex        g_mu;
Progress          g_progress[kKindCount];
std::atomic<bool> g_active{false};

// What each kind is called in the line, in Kind order.
const char* KindName(size_t i) {
    static const char* const kNames[kKindCount] = {L10N_MARK("pictures")};
    return l10n::T(kNames[i]);
}

bool InFlight(const Progress& p) { return p.total > p.done + p.failed; }

}  // namespace

void Update(Kind kind, const Progress& progress) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_progress[static_cast<size_t>(kind)] = progress;
    bool any = false;
    for (const Progress& p : g_progress) any = any || InFlight(p);
    g_active.store(any, std::memory_order_relaxed);
}

bool Active() { return g_active.load(std::memory_order_relaxed); }

size_t Line(char* buf, size_t size) {
    if (size == 0) return 0;
    buf[0] = '\0';
    if (!Active()) return 0;
    Progress copy[kKindCount];
    {
        std::lock_guard<std::mutex> lk(g_mu);
        for (size_t i = 0; i < kKindCount; ++i) copy[i] = g_progress[i];
    }
    std::string line = l10n::T("Downloading custom content:");
    bool any = false;
    for (size_t i = 0; i < kKindCount; ++i) {
        const Progress& p = copy[i];
        if (!InFlight(p)) continue;
        char part[160];
        const std::string done = offer::BytesText(p.bytesDone), total = offer::BytesText(p.bytesTotal);
        const int n = p.failed == 0
            ? l10n::Fmt(part, sizeof(part), l10n::T("%1$s %2$llu/%3$llu (%4$s of %5$s)"), KindName(i),
                        static_cast<unsigned long long>(p.done), static_cast<unsigned long long>(p.total),
                        done.c_str(), total.c_str())
            : l10n::Fmt(part, sizeof(part), l10n::T("%1$s %2$llu/%3$llu (%4$s of %5$s), %6$llu failed"), KindName(i),
                        static_cast<unsigned long long>(p.done), static_cast<unsigned long long>(p.total),
                        done.c_str(), total.c_str(), static_cast<unsigned long long>(p.failed));
        if (n < 0) continue;
        line += any ? "; " : " ";
        line += part;
        any = true;
    }
    if (!any) return 0;
    std::snprintf(buf, size, "%s", line.c_str());
    return std::string(buf).size();
}

bool RunSelftest() {
    static const bool kVerdict = [] {
        int pass = 0, total = 0;
        auto check = [&](bool ok, const char* what) {
            ++total;
            if (ok) { ++pass; return; }
            ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "transfer_hud selftest FAIL: %s", what);
        };
        char line[256];
        check(!Active() && Line(line, sizeof(line)) == 0, "nothing is in flight at boot");

        Progress p;
        p.total = 12;
        p.done = 3;
        p.bytesTotal = 8ull * 1024 * 1024 + 400 * 1024;
        p.bytesDone = 2ull * 1024 * 1024 + 100 * 1024;
        Update(Kind::Pictures, p);
        const size_t n = Line(line, sizeof(line));
        const std::string shown = line;
        check(Active() && n == shown.size() && shown.find("3/12") != std::string::npos &&
                  shown.find("failed") == std::string::npos,
              "a kind in flight shows its done over its total, and no failure");
        p.failed = 1;
        Update(Kind::Pictures, p);
        Line(line, sizeof(line));
        check(std::string(line).find("1 failed") != std::string::npos, "a failed id is said to have failed");

        p.done = 10;  // one failed, ten done: one id is still out
        Update(Kind::Pictures, p);
        check(Active(), "a kind with an id still out is in flight");
        p.done = 12;
        p.failed = 0;
        Update(Kind::Pictures, p);
        check(!Active() && Line(line, sizeof(line)) == 0, "a kind whose every id finished shows nothing");
        Update(Kind::Pictures, Progress{});

        if (pass == total)
            UE_LOGI("transfer_hud selftest: ALL PASS (%d checks)", total);
        else
            ue_wrap::log::WriteUncaptured(ue_wrap::log::Level::Error, "transfer_hud selftest: %d/%d checks passed", pass,
                                          total);
        return pass == total;
    }();
    return kVerdict;
}

}  // namespace coop::content_policy::transfer_hud
