// coop/content_policy/transfer_hud.cpp -- see coop/content_policy/transfer_hud.h.

#include "coop/content_policy/transfer_hud.h"

#include "coop/content_policy/offer.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <mutex>
#include <string>

namespace coop::content_policy::transfer_hud {
namespace {

std::mutex        g_mu;
Progress          g_progress[kKindCount];
std::atomic<bool> g_active{false};
std::atomic<uint32_t> g_revision{0};

bool InFlight(const Progress& p) { return p.total > p.done + p.failed; }

}  // namespace

void Update(Kind kind, const Progress& progress) {
    std::lock_guard<std::mutex> lk(g_mu);
    g_progress[static_cast<size_t>(kind)] = progress;
    bool any = false;
    for (const Progress& p : g_progress) any = any || InFlight(p);
    g_active.store(any, std::memory_order_relaxed);
    g_revision.fetch_add(1, std::memory_order_release);
}

bool Active() { return g_active.load(std::memory_order_relaxed); }

uint32_t Revision() { return g_revision.load(std::memory_order_acquire); }

size_t Line(char* buf, size_t size) {
    static_assert(kKindCount == 1, "a second kind brings its own sentence, and says how two stand together");
    if (size == 0) return 0;
    buf[0] = '\0';
    if (!Active()) return 0;
    Progress p;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        p = g_progress[static_cast<size_t>(Kind::Pictures)];
    }
    if (!InFlight(p)) return 0;
    const std::string done = offer::BytesText(p.bytesDone), total = offer::BytesText(p.bytesTotal);
    const int n = p.failed == 0
        ? l10n::Fmt(buf, size, l10n::T("downloading pictures %1$llu of %2$llu   %3$s of %4$s"),
                    static_cast<unsigned long long>(p.done), static_cast<unsigned long long>(p.total), done.c_str(),
                    total.c_str())
        : l10n::Fmt(buf, size, l10n::T("downloading pictures %1$llu of %2$llu, %5$llu failed   %3$s of %4$s"),
                    static_cast<unsigned long long>(p.done), static_cast<unsigned long long>(p.total), done.c_str(),
                    total.c_str(), static_cast<unsigned long long>(p.failed));
    return n < 0 ? 0 : static_cast<size_t>(n);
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
        check(Active() && n == shown.size() && shown.find("3 of 12") != std::string::npos &&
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
