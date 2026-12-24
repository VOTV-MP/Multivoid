// coop/commands/command_complete.cpp -- see coop/commands/command_complete.h.

#include "coop/commands/command_complete.h"

#include "coop/commands/command_line.h"
#include "coop/config/config_registry.h"
#include "coop/text/name_filter.h"
#include "l10n/mark.h"

#include <algorithm>
#include <cstdio>

namespace coop::commands {
namespace {

CompletionNode CopyNode(const Registry& reg, const CommandSpec& c) {
    CompletionNode out;
    out.name = c.name;
    out.description = c.description;
    out.usage = reg.Usage(c);
    out.aliases = c.aliases;
    out.args = c.args;
    out.hasHandler = (c.handler != nullptr);
    out.targeted = c.Targeted();
    out.subVerbs.reserve(c.subVerbs.size());
    for (const CommandSpec& sub : c.subVerbs)
        out.subVerbs.push_back(CopyNode(reg, sub));
    return out;
}

std::vector<SettingHint> CollectSettings() {
    std::vector<SettingHint> out;
    size_t count = 0;
    const auto* rows = coop::config_registry::Rows(count);
    for (size_t i = 0; i < count; ++i) {
        const auto& r = rows[i];
        if (!coop::config_registry::IsServerScope(&r) || coop::config_registry::IsResultRow(&r) ||
            coop::config_registry::IsCredentialKey(r.key)) {
            continue;
        }
        SettingHint sh;
        sh.key = r.key ? r.key : "";
        sh.desc = r.desc ? r.desc : "";
        if (r.kind == coop::config_registry::Kind::Flag) {
            sh.valueChoices = {"true", "false"};
        } else if (r.kind == coop::config_registry::Kind::Enum && r.tokens) {
            std::string_view tv(r.tokens);
            size_t pos = 0;
            while (pos <= tv.size()) {
                const size_t bar = tv.find('|', pos);
                const std::string_view tok =
                    (bar == std::string_view::npos) ? tv.substr(pos) : tv.substr(pos, bar - pos);
                if (!tok.empty()) sh.valueChoices.emplace_back(tok);
                if (bar == std::string_view::npos) break;
                pos = bar + 1;
            }
        }
        out.push_back(std::move(sh));
    }
    std::sort(out.begin(), out.end(),
              [](const SettingHint& a, const SettingHint& b) { return a.key < b.key; });
    return out;
}

size_t QuoteLen(std::string_view line, size_t i) {
    const unsigned char c = static_cast<unsigned char>(line[i]);
    if (c == '"') return 1;
    if (c == 0xE2 && i + 2 < line.size() &&
        static_cast<unsigned char>(line[i + 1]) == 0x80) {
        const unsigned char third = static_cast<unsigned char>(line[i + 2]);
        if (third == 0x9C || third == 0x9D) return 3;
    }
    return 0;
}

struct TokenSpan {
    std::string text;
    size_t rawBegin = 0;
    size_t rawEnd = 0;
    bool closed = true;
};

struct CursorTokens {
    std::vector<TokenSpan> tokens;
    size_t activeIndex = 0;
};

CursorTokens TokenizeToCursor(std::string_view line) {
    CursorTokens res;
    const size_t n = line.size();
    size_t i = 0;
    while (i < n) {
        while (i < n && line[i] == ' ') ++i;
        if (i >= n) break;
        const size_t begin = i;
        const size_t open = QuoteLen(line, i);
        if (open != 0) {
            const size_t start = i + open;
            size_t j = start;
            while (j < n && QuoteLen(line, j) == 0) ++j;
            const bool closed = (j < n);
            const size_t end = closed ? j + QuoteLen(line, j) : n;
            res.tokens.push_back(TokenSpan{std::string(line.substr(start, j - start)), begin, end, closed});
            i = end;
        } else {
            size_t j = i;
            while (j < n && line[j] != ' ') ++j;
            res.tokens.push_back(TokenSpan{std::string(line.substr(i, j - i)), begin, j, true});
            i = j;
        }
    }
    const bool trailingSpace = !line.empty() && line.back() == ' ' &&
                               (res.tokens.empty() || res.tokens.back().closed);
    res.activeIndex = (res.tokens.empty() || trailingSpace)
                          ? res.tokens.size()
                          : (res.tokens.size() - 1);
    return res;
}

bool StartsWithFold(const std::u32string& hay, const std::u32string& needle) {
    return hay.size() >= needle.size() && hay.compare(0, needle.size(), needle) == 0;
}

bool ContainsFold(const std::u32string& hay, const std::u32string& needle) {
    return needle.empty() || hay.find(needle) != std::u32string::npos;
}

std::string QuoteIfNeeded(std::string_view word) {
    const bool needsQuotes = word.find(' ') != std::string_view::npos ||
                             (!word.empty() && QuoteLen(word, 0) != 0);
    if (!needsQuotes) return std::string(word);
    return "\"" + std::string(word) + "\"";
}

bool HasVisibleVerbs(const CompletionNode& n) {
    if (n.hasHandler) return true;
    for (const auto& sub : n.subVerbs)
        if (HasVisibleVerbs(sub)) return true;
    return false;
}

const CompletionNode* FindRootNode(const CompletionCatalog& cat,
                                   std::string_view word,
                                   const Alias** outAlias) {
    if (outAlias) *outAlias = nullptr;
    for (const auto& r : cat.roots) {
        if (EqualsAsciiNoCase(word, r.name)) return &r;
        for (const Alias& a : r.aliases) {
            if (!EqualsAsciiNoCase(word, a.name)) continue;
            if (outAlias) *outAlias = &a;
            return &r;
        }
    }
    return nullptr;
}

void SuggestRoots(const CompletionCatalog& cat,
                  std::string_view prefix,
                  bool appendSpace,
                  std::vector<CompletionCandidate>& out) {
    const std::u32string needle = coop::text::FoldForMatch(prefix);
    struct Item {
        CompletionCandidate c;
        bool isPrefix = false;
    };
    std::vector<Item> items;
    for (const auto& r : cat.roots) {
        if (!HasVisibleVerbs(r)) continue;
        const std::u32string folded = coop::text::FoldForMatch(r.name);
        if (ContainsFold(folded, needle)) {
            items.push_back(Item{
                CompletionCandidate{r.name, "/" + r.name, r.description, appendSpace},
                StartsWithFold(folded, needle),
            });
        }
        for (const Alias& a : r.aliases) {
            const std::u32string af = coop::text::FoldForMatch(a.name);
            if (ContainsFold(af, needle)) {
                items.push_back(Item{
                    CompletionCandidate{a.name, "/" + a.name, "-> /" + r.name + " " + a.presetWords,
                                        appendSpace},
                    StartsWithFold(af, needle),
                });
            }
        }
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.isPrefix != b.isPrefix) return a.isPrefix > b.isPrefix;
        return a.c.displayText < b.c.displayText;
    });
    for (auto& it : items) out.push_back(std::move(it.c));
}

// `mutedOnly` is a Muted argument: the muted players alone, seated or away. Every other argument names a
// seated player, so an away one is not offered.
void SuggestPlayers(std::string_view prefix,
                    bool allowSelectors,
                    bool mutedOnly,
                    const std::vector<PlayerHint>& players,
                    std::vector<CompletionCandidate>& out) {
    const std::u32string needle = coop::text::FoldForMatch(prefix);
    const bool hashMode = !prefix.empty() && prefix[0] == '#';

    struct Item {
        CompletionCandidate c;
        bool isPrefix = false;
    };
    std::vector<Item> items;
    for (const auto& p : players) {
        if (mutedOnly ? !p.muted : p.away) continue;
        if (hashMode) {
            if (p.playerNo == 0) continue;
            char num[16];
            std::snprintf(num, sizeof(num), "#%u", static_cast<unsigned>(p.playerNo));
            const std::string_view numSv(num);
            if (numSv.rfind(prefix, 0) == 0) {
                items.push_back(Item{
                    CompletionCandidate{std::string(numSv), std::string(numSv), p.nick, true},
                    true,
                });
            }
            continue;
        }
        const std::string& name = p.away && p.nick.empty() ? p.shortId : p.nick;
        const std::u32string fn = coop::text::FoldForMatch(name);
        if (ContainsFold(fn, needle)) {
            char idBuf[24] = {};
            if (p.playerNo != 0)
                std::snprintf(idBuf, sizeof(idBuf), "#%u", static_cast<unsigned>(p.playerNo));
            items.push_back(Item{
                CompletionCandidate{QuoteIfNeeded(name), name, p.away ? p.shortId : std::string(idBuf), true},
                StartsWithFold(fn, needle),
            });
        }
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.isPrefix != b.isPrefix) return a.isPrefix > b.isPrefix;
        return a.c.displayText < b.c.displayText;
    });
    for (auto& it : items) out.push_back(std::move(it.c));

    if (allowSelectors && !hashMode) {
        // The descriptions are msgids: the chat input translates a hint where it draws it.
        struct Sel { const char* tok; const char* desc; };
        constexpr Sel kSelectors[] = {
            {"@s", L10N_MARK("yourself")},
            {"@p", L10N_MARK("nearest player")},
            {"@a", L10N_MARK("all players")},
            {"@r", L10N_MARK("random player")},
        };
        for (const Sel& s : kSelectors) {
            if (prefix.empty() || std::string_view(s.tok).rfind(prefix, 0) == 0) {
                out.push_back(CompletionCandidate{s.tok, s.tok, s.desc, true});
            }
        }
    }
}

void SuggestSettings(const CompletionCatalog& cat,
                     std::string_view prefix,
                     std::vector<CompletionCandidate>& out) {
    const std::u32string needle = coop::text::FoldForMatch(prefix);
    std::vector<CompletionCandidate> substr;
    for (const auto& s : cat.settings) {
        const std::u32string fk = coop::text::FoldForMatch(s.key);
        if (StartsWithFold(fk, needle))
            out.push_back(CompletionCandidate{s.key, s.key, s.desc, true});
        else if (ContainsFold(fk, needle))
            substr.push_back(CompletionCandidate{s.key, s.key, s.desc, true});
    }
    for (auto& c : substr) out.push_back(std::move(c));
}

void SuggestChoices(const std::vector<std::string>& choices,
                    std::string_view prefix,
                    std::string_view hint,
                    std::vector<CompletionCandidate>& out) {
    const std::u32string needle = coop::text::FoldForMatch(prefix);
    for (const auto& ch : choices) {
        const std::u32string fc = coop::text::FoldForMatch(ch);
        if (StartsWithFold(fc, needle))
            out.push_back(CompletionCandidate{ch, ch, std::string(hint), true});
    }
}

}  // namespace

std::shared_ptr<const CompletionCatalog> BuildCompletionCatalog(const Registry& reg) {
    auto cat = std::make_shared<CompletionCatalog>();
    const auto& roots = reg.Roots();
    cat->roots.reserve(roots.size());
    for (const auto& r : roots) cat->roots.push_back(CopyNode(reg, *r));
    std::sort(cat->roots.begin(), cat->roots.end(),
              [](const CompletionNode& a, const CompletionNode& b) { return a.name < b.name; });
    cat->settings = CollectSettings();
    return cat;
}

CompletionResult CompleteCommandLine(const CompletionCatalog& catalog,
                                     std::string_view afterSlash,
                                     const std::vector<PlayerHint>& players) {
    CompletionResult res;
    const CursorTokens cur = TokenizeToCursor(afterSlash);
    const std::string_view activeWord =
        (cur.activeIndex < cur.tokens.size()) ? std::string_view(cur.tokens[cur.activeIndex].text)
                                              : std::string_view();
    if (cur.activeIndex < cur.tokens.size()) {
        res.replaceFrom = cur.tokens[cur.activeIndex].rawBegin;
        res.replaceLen = cur.tokens[cur.activeIndex].rawEnd - res.replaceFrom;
    } else {
        res.replaceFrom = afterSlash.size();
        res.replaceLen = 0;
    }

    if (cur.activeIndex == 0) {
        SuggestRoots(catalog, activeWord, true, res.candidates);
        const Alias* alias = nullptr;
        if (const CompletionNode* exact = FindRootNode(catalog, activeWord, &alias)) {
            if (HasVisibleVerbs(*exact)) {
                res.usageLine = exact->usage;
                res.usageDesc = exact->description;
            }
        }
        return res;
    }

    const Alias* alias = nullptr;
    const CompletionNode* root = FindRootNode(catalog, cur.tokens[0].text, &alias);
    if (!root || !HasVisibleVerbs(*root)) return res;

    std::vector<std::string> completedWords;
    completedWords.push_back(root->name);
    if (alias) {
        const ParsedLine preset = SplitLine(alias->presetWords);
        for (const std::string& w : preset.words) completedWords.push_back(w);
    }
    for (size_t i = 1; i < cur.activeIndex; ++i)
        completedWords.push_back(cur.tokens[i].text);

    const CompletionNode* node = root;
    size_t next = 1;
    std::vector<const ArgSpec*> effectiveArgs;
    size_t pivotCount = 0;

    while (next <= completedWords.size()) {
        if (node->targeted) {
            if (next == completedWords.size()) {
                res.usageLine = node->usage;
                res.usageDesc = node->description;
                const ArgSpec& targetArg = node->args[0];
                if (targetArg.kind == ArgKind::Player || targetArg.kind == ArgKind::PlayerOrId)
                    SuggestPlayers(activeWord, false, false, players, res.candidates);
                return res;
            }
            const size_t verbAt = next + 1;
            if (verbAt == completedWords.size()) break;
            const CompletionNode* hit = nullptr;
            for (const auto& sub : node->subVerbs) {
                if (EqualsAsciiNoCase(completedWords[verbAt], sub.name)) { hit = &sub; break; }
            }
            if (!hit) break;
            effectiveArgs.push_back(&node->args[0]);
            ++pivotCount;
            node = hit;
            next = verbAt + 1;
            continue;
        }
        if (next == completedWords.size()) break;
        const CompletionNode* hit = nullptr;
        for (const auto& sub : node->subVerbs) {
            if (EqualsAsciiNoCase(completedWords[next], sub.name)) { hit = &sub; break; }
        }
        if (!hit) break;
        node = hit;
        ++next;
    }

    res.usageLine = node->usage;
    res.usageDesc = node->description;

    const size_t expectedVerbAt = node->targeted ? next + 1 : next;
    if (expectedVerbAt == completedWords.size() && !node->subVerbs.empty()) {
        const std::u32string needle = coop::text::FoldForMatch(activeWord);
        for (const auto& sub : node->subVerbs) {
            if (!HasVisibleVerbs(sub)) continue;
            if (StartsWithFold(coop::text::FoldForMatch(sub.name), needle)) {
                const bool needMore = !sub.subVerbs.empty() || !sub.args.empty();
                res.candidates.push_back(
                    CompletionCandidate{sub.name, sub.name, sub.description, needMore});
            }
        }
        if (!node->hasHandler) return res;
    }

    if (!node->hasHandler) return res;
    for (const ArgSpec& a : node->args) effectiveArgs.push_back(&a);

    const size_t argOffset = completedWords.size() - next;
    const size_t argIdx = pivotCount + argOffset;
    if (argIdx >= effectiveArgs.size()) return res;

    const ArgSpec& arg = *effectiveArgs[argIdx];
    const bool isSetOrReset = (node->name == "set" || node->name == "reset") && pivotCount == 0;
    if (node->name == "help" && argIdx == 0) {
        SuggestRoots(catalog, activeWord, false, res.candidates);
        return res;
    }
    if (isSetOrReset && argOffset == 0) {
        SuggestSettings(catalog, activeWord, res.candidates);
        return res;
    }
    if (node->name == "set" && argOffset == 1 && next < completedWords.size()) {
        const std::string& key = completedWords[next];
        for (const auto& s : catalog.settings) {
            if (EqualsAsciiNoCase(s.key, key)) {
                if (!s.valueChoices.empty())
                    SuggestChoices(s.valueChoices, activeWord, s.desc, res.candidates);
                else if (!s.desc.empty())
                    res.usageDesc = s.desc;
                break;
            }
        }
        return res;
    }

    switch (arg.kind) {
        case ArgKind::Player:
        case ArgKind::PlayerOrId:
        case ArgKind::Players:
            SuggestPlayers(activeWord, true, false, players, res.candidates);
            break;
        case ArgKind::Muted:
            res.mutedWord = true;
            SuggestPlayers(activeWord, false, true, players, res.candidates);
            break;
        case ArgKind::Boolean:
            SuggestChoices({"true", "false"}, activeWord, arg.name, res.candidates);
            break;
        case ArgKind::Duration: {
            std::vector<std::string> choices{"5m", "30m", "1h", "1d"};
            if (arg.allowForever) choices.emplace_back("forever");
            SuggestChoices(choices, activeWord, L10N_MARK("duration"), res.candidates);
            break;
        }
        default:
            break;
    }
    return res;
}

}  // namespace coop::commands
