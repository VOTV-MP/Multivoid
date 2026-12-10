// coop/commands/command_complete.cpp -- see coop/commands/command_complete.h.

#include "coop/commands/command_complete.h"

#include "coop/commands/command_line.h"
#include "coop/config/config_registry.h"
#include "coop/text/case_fold.h"
#include "coop/text/utf8_codec.h"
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
    out.consoleOnly = c.consoleOnly;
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
        if (!coop::config_registry::IsServerScope(&r) ||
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

std::u32string Fold(std::string_view utf8) {
    std::u32string out;
    if (utf8.empty()) return out;
    const std::wstring w = coop::text::FromUtf8Lossy(utf8.data(), utf8.size());
    for (size_t i = 0; i < w.size();) {
        uint32_t cp = 0;
        const size_t units = coop::text::DecodeCodepoint(w, i, &cp);
        out.push_back(coop::text::CaseFold(cp));
        i += (units != 0) ? units : 1;
    }
    return out;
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

bool HasVisibleVerbs(const CompletionNode& n, bool isOperator) {
    if (n.hasHandler) return !(n.consoleOnly && !isOperator);
    for (const auto& sub : n.subVerbs)
        if (HasVisibleVerbs(sub, isOperator)) return true;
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
                  bool isOperator,
                  bool appendSpace,
                  std::vector<CompletionCandidate>& out) {
    const std::u32string needle = Fold(prefix);
    struct Item {
        CompletionCandidate c;
        bool isPrefix = false;
    };
    std::vector<Item> items;
    for (const auto& r : cat.roots) {
        if (!HasVisibleVerbs(r, isOperator)) continue;
        const std::u32string folded = Fold(r.name);
        if (ContainsFold(folded, needle)) {
            items.push_back(Item{
                CompletionCandidate{r.name, "/" + r.name, r.description, appendSpace},
                StartsWithFold(folded, needle),
            });
        }
        for (const Alias& a : r.aliases) {
            const std::u32string af = Fold(a.name);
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

void SuggestPlayers(std::string_view prefix,
                    bool allowSelectors,
                    const std::vector<PlayerHint>& players,
                    std::vector<CompletionCandidate>& out) {
    const std::u32string needle = Fold(prefix);
    const bool hashMode = !prefix.empty() && prefix[0] == '#';

    struct Item {
        CompletionCandidate c;
        bool isPrefix = false;
    };
    std::vector<Item> items;
    for (const auto& p : players) {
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
        const std::u32string fn = Fold(p.nick);
        if (ContainsFold(fn, needle)) {
            char idBuf[24] = {};
            if (p.playerNo != 0)
                std::snprintf(idBuf, sizeof(idBuf), "#%u", static_cast<unsigned>(p.playerNo));
            items.push_back(Item{
                CompletionCandidate{QuoteIfNeeded(p.nick), p.nick, idBuf, true},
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
    const std::u32string needle = Fold(prefix);
    std::vector<CompletionCandidate> substr;
    for (const auto& s : cat.settings) {
        const std::u32string fk = Fold(s.key);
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
    const std::u32string needle = Fold(prefix);
    for (const auto& ch : choices) {
        const std::u32string fc = Fold(ch);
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
                                     bool isOperator,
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
        SuggestRoots(catalog, activeWord, isOperator, true, res.candidates);
        const Alias* alias = nullptr;
        if (const CompletionNode* exact = FindRootNode(catalog, activeWord, &alias)) {
            if (HasVisibleVerbs(*exact, isOperator)) {
                res.usageLine = exact->usage;
                res.usageDesc = exact->description;
            }
        }
        return res;
    }

    const Alias* alias = nullptr;
    const CompletionNode* root = FindRootNode(catalog, cur.tokens[0].text, &alias);
    if (!root || !HasVisibleVerbs(*root, isOperator)) return res;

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
                    SuggestPlayers(activeWord, false, players, res.candidates);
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

    if (node->consoleOnly && !isOperator) return res;
    res.usageLine = node->usage;
    res.usageDesc = node->description;

    const size_t expectedVerbAt = node->targeted ? next + 1 : next;
    if (expectedVerbAt == completedWords.size() && !node->subVerbs.empty()) {
        const std::u32string needle = Fold(activeWord);
        for (const auto& sub : node->subVerbs) {
            if (!HasVisibleVerbs(sub, isOperator)) continue;
            if (StartsWithFold(Fold(sub.name), needle)) {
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
        SuggestRoots(catalog, activeWord, isOperator, false, res.candidates);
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
            SuggestPlayers(activeWord, true, players, res.candidates);
            break;
        case ArgKind::Boolean:
            SuggestChoices({"true", "false"}, activeWord, arg.name, res.candidates);
            break;
        case ArgKind::Duration:
            SuggestChoices({"5m", "30m", "1h", "1d"}, activeWord, L10N_MARK("duration"), res.candidates);
            break;
        default:
            break;
    }
    return res;
}

}  // namespace coop::commands
