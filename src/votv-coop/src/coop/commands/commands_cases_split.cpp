// coop/commands/commands_cases_split.cpp -- the cases of the command line's tokenizer
// (command_line.h): SplitLine over pinned lines, each case a fixed text and the words and offsets it
// must give. Called from RunSelftest, first, so its first case is the red arm's.

#include "coop/commands/command_line.h"
#include "coop/commands/commands_selftest.h"

#include <cstddef>
#include <initializer_list>
#include <string>

namespace coop::commands {
namespace {

// UTF-8 spelled out as bytes: the file's own encoding is not what is under test.
const char kLQuote[] = "\xE2\x80\x9C";  // U+201C
const char kRQuote[] = "\xE2\x80\x9D";  // U+201D

bool SameWords(const ParsedLine& p, std::initializer_list<const char*> want) {
    if (p.words.size() != want.size() || p.begins.size() != want.size()) return false;
    size_t i = 0;
    for (const char* w : want)
        if (p.words[i++] != w) return false;
    return true;
}

bool SameBegins(const ParsedLine& p, std::initializer_list<size_t> want) {
    if (p.begins.size() != want.size()) return false;
    size_t i = 0;
    for (size_t b : want)
        if (p.begins[i++] != b) return false;
    return true;
}

}  // namespace

void SplitCases(Checker& check, bool breakIt) {
    {
        const ParsedLine p = SplitLine("kick Bob");
        const size_t expectedWords = breakIt ? 3 : 2;
        check(p.words.size() == expectedWords && SameWords(p, {"kick", "Bob"}) &&
                  SameBegins(p, {0, 5}),
              "split: kick Bob is two words at 0 and 5");
    }
    check(SameWords(SplitLine("  kick   Bob  "), {"kick", "Bob"}),
          "split: a run of spaces separates once, the ends make no word");
    {
        const ParsedLine p = SplitLine("ban \"Bob Smith\" griefing");
        check(SameWords(p, {"ban", "Bob Smith", "griefing"}) && SameBegins(p, {0, 4, 16}),
              "split: a quoted word keeps its spaces; begins is the opening quote");
    }
    check(SameWords(SplitLine("say \"unclosed text"), {"say", "unclosed text"}),
          "split: an unclosed quote runs to the end");
    check(SameWords(SplitLine("a\"b c"), {"a\"b", "c"}), "split: a quote inside a word is a byte");
    check(SameWords(SplitLine("x \"\""), {"x", ""}), "split: an empty quoted word is a word");
    check(SameWords(SplitLine("\"a b\"c"), {"a b", "c"}), "split: a closing quote ends its word");
    {
        const std::string curly = std::string("msg Bob ") + kLQuote + "hi there" + kRQuote;
        check(SameWords(SplitLine(curly), {"msg", "Bob", "hi there"}),
              "split: U+201C and U+201D quote like \"");
    }
    check(SplitLine("").words.empty() && SplitLine("   ").words.empty(),
          "split: nothing makes no words");
}

}  // namespace coop::commands
