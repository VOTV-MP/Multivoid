// coop/interactables/claim_classes.cpp -- see coop/interactables/claim_classes.h.

#include "coop/interactables/claim_classes.h"

#include <cwchar>
#include <vector>

namespace coop::claim_classes {
namespace {

std::vector<Rule> g_rules;

// The key starts with `word` and an underscore.
bool HasPrefix(const std::wstring& key, const wchar_t* word) {
    const size_t n = std::wcslen(word);
    return key.size() > n && key.compare(0, n, word) == 0 && key[n] == L'_';
}

}  // namespace

bool SameClass(const Rule& a, const Rule& b) {
    return a.match == b.match && std::wcscmp(a.word, b.word) == 0;
}

void Register(const Rule& rule) {
    for (Rule& r : g_rules) {
        if (SameClass(r, rule)) {
            r = rule;
            return;
        }
    }
    g_rules.push_back(rule);
}

bool Lookup(const std::wstring& key, Rule* out) {
    const Rule* best = nullptr;
    size_t bestLen = 0;
    for (const Rule& r : g_rules) {
        if (r.match == Match::Exact) {
            if (key == r.word) {
                *out = r;
                return true;
            }
        } else if (HasPrefix(key, r.word)) {
            const size_t len = std::wcslen(r.word);
            if (len > bestLen) {
                best = &r;
                bestLen = len;
            }
        }
    }
    if (!best) return false;
    *out = *best;
    return true;
}

}  // namespace coop::claim_classes
