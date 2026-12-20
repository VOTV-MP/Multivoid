// coop/notice/hint_queue.cpp -- see coop/notice/hint_queue.h.

#include "coop/notice/hint_queue.h"

#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace coop::hint_feed {
namespace {

constexpr size_t kNames = 3;   // a joined row names up to this many players, then counts them

size_t IndexOf(Kind k) { return static_cast<size_t>(k); }

bool Has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

// The one row a window of Join lines reads as: the nicks in a sentence up to kNames, a count past that.
std::string JoinedText(const std::vector<std::string>& who) {
    char buf[256];
    int written = -1;
    if (who.size() == 2)
        written = l10n::Fmt(buf, sizeof(buf), l10n::T("%1$s and %2$s joined the game"), who[0].c_str(), who[1].c_str());
    else if (who.size() == kNames)
        written = l10n::Fmt(buf, sizeof(buf), l10n::T("%1$s, %2$s and %3$s joined the game"), who[0].c_str(), who[1].c_str(),
                            who[2].c_str());
    else
        written = l10n::Fmt(buf, sizeof(buf),
                            l10n::Tn("%1$llu player joined the game", "%1$llu players joined the game", who.size()),
                            static_cast<unsigned long long>(who.size()));
    return written >= 0 ? std::string(buf) : std::string();
}

// The one row a window of Leave lines reads as: how many left.
std::string LeftText(const std::vector<std::string>& who) {
    char buf[256];
    const int written = l10n::Fmt(buf, sizeof(buf),
                                  l10n::Tn("%1$llu player left the game", "%1$llu players left the game", who.size()),
                                  static_cast<unsigned long long>(who.size()));
    return written >= 0 ? std::string(buf) : std::string();
}

}  // namespace

void Queue::Add(std::string text, Kind kind, uint8_t level, const Style& style, uint64_t nowMs) {
    if (text.empty() || kind >= Kind::kCount) return;
    const uint64_t delayMs = style.delayMs;
    Line line{std::move(text), kind, level, style, nowMs + delayMs};
    if (delayMs > 0) {
        delayed_.push_back(std::move(line));
        return;
    }
    Admit(std::move(line), nowMs);
}

void Queue::Admit(Line line, uint64_t nowMs) {
    // Only the joins and the leaves arrive in bursts that read as one sentence; every other line is its own row at once.
    if (cfg_.windowMs == 0 || (line.kind != Kind::Join && line.kind != Kind::Leave)) {
        Row row{std::move(line.text), line.kind, line.level, std::move(line.style)};
        Enqueue(std::move(row), nowMs);
        return;
    }
    Window& w = windows_[IndexOf(line.kind)];
    if (!w.open) {
        w.open = true;
        w.openedMs = nowMs;
    }
    w.lines.push_back(std::move(line));
}

// A window's lines as one row. Lines that all name their actor read as one sentence; lines that do not are joined by a newline in
// their first-seen order, at the highest level any of them has.
void Queue::Close(Window& w, uint64_t nowMs) {
    std::vector<Line> lines = std::move(w.lines);
    w.lines.clear();
    w.open = false;
    if (lines.empty()) return;
    const Kind kind = lines.front().kind;
    uint8_t level = 0;
    for (const Line& l : lines) level = std::max(level, l.level);
    const bool byActor = std::all_of(lines.begin(), lines.end(), [](const Line& l) { return !l.style.actor.empty(); });
    std::vector<std::string> texts;
    if (byActor) {
        std::vector<std::string> who;
        for (const Line& l : lines)
            if (!Has(who, l.style.actor)) who.push_back(l.style.actor);
        if (who.size() == 1) texts.push_back(lines.front().text);
        else texts.push_back(kind == Kind::Join ? JoinedText(who) : LeftText(who));
    } else {
        for (Line& l : lines)
            if (!Has(texts, l.text)) texts.push_back(std::move(l.text));
    }
    tally_.merged += lines.size() - 1;
    std::string text;
    for (const std::string& t : texts) {
        if (t.empty()) continue;
        if (!text.empty()) text += '\n';
        text += t;
    }
    if (!text.empty()) Enqueue(Row{std::move(text), kind, level, std::move(lines.front().style)}, nowMs);
}

// The one dedupe: a refusal repeated while the same refusal stands (within refusalDedupeMs) or waits. A join, a leave, a presence
// line, a host notice and a confirmation are real events, however alike their text, and are never eaten.
void Queue::Enqueue(Row row, uint64_t nowMs) {
    if (row.kind == Kind::Refusal) {
        for (const StandRow& s : standing_)
            if (s.kind == Kind::Refusal && s.text == row.text && nowMs - s.atMs < cfg_.refusalDedupeMs) {
                ++tally_.deduped;
                return;
            }
        for (const WaitRow& w : waiting_)
            if (w.row.kind == Kind::Refusal && w.row.text == row.text) {
                ++tally_.deduped;
                return;
            }
    }
    waiting_.push_back(WaitRow{std::move(row), nowMs});
}

void Queue::Tick(uint64_t nowMs, EmitFn emit, void* ctx) {
    standing_.erase(std::remove_if(standing_.begin(), standing_.end(),
                                   [&](const StandRow& s) { return nowMs - s.atMs >= cfg_.lifeMs; }),
                    standing_.end());
    for (size_t i = 0; i < delayed_.size();) {
        if (delayed_[i].dueMs > nowMs) {
            ++i;
            continue;
        }
        Line due = std::move(delayed_[i]);
        delayed_.erase(delayed_.begin() + static_cast<std::ptrdiff_t>(i));
        Admit(std::move(due), nowMs);
    }
    for (Window& w : windows_)
        if (w.open && nowMs - w.openedMs >= cfg_.windowMs) Close(w, nowMs);
    // The places that freed are filled first, so a row that waited exactly for a row's life still stands; only a row that found
    // no place within its bound is dropped.
    while (!waiting_.empty() && standing_.size() < static_cast<size_t>(cfg_.cap)) {
        Row row = std::move(waiting_.front().row);
        waiting_.pop_front();
        if (emit && emit(ctx, row)) {
            ++tally_.emitted;
            standing_.push_back(StandRow{std::move(row.text), row.kind, nowMs});
        } else {
            ++tally_.refused;
        }
    }
    uint64_t dropped = 0;
    while (!waiting_.empty() && nowMs - waiting_.front().queuedMs > cfg_.maxWaitMs) {
        waiting_.pop_front();
        ++dropped;
    }
    if (dropped > 0) {
        tally_.dropped += dropped;
        UE_LOGI("hint_feed: %llu waiting row(s) dropped after %llu ms without a free place in the feed",
                static_cast<unsigned long long>(dropped), static_cast<unsigned long long>(cfg_.maxWaitMs));
    }
}

void Queue::Clear() {
    for (Window& w : windows_) {
        w.open = false;
        w.lines.clear();
    }
    delayed_.clear();
    waiting_.clear();
    standing_.clear();
}

}  // namespace coop::hint_feed
