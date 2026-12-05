#include "coop/text/profanity_filter.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace coop::text {
namespace {

struct Cp {
    uint32_t cp        = 0;
    size_t   byteStart = 0;
    size_t   byteEnd   = 0;
};

std::vector<Cp> DecodeUtf8(std::string_view s) {
    std::vector<Cp> out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        const uint8_t b0 = static_cast<uint8_t>(s[i]);
        if (b0 < 0x80u) {
            out.push_back(Cp{b0, i, i + 1});
            ++i;
        } else if ((b0 & 0xE0u) == 0xC0u && i + 1 < s.size()) {
            const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            if ((b1 & 0xC0u) == 0x80u) {
                const uint32_t cp = ((b0 & 0x1Fu) << 6) | (b1 & 0x3Fu);
                out.push_back(Cp{cp, i, i + 2});
                i += 2;
            } else {
                out.push_back(Cp{0xFFFDu, i, i + 1});
                ++i;
            }
        } else if ((b0 & 0xF0u) == 0xE0u && i + 2 < s.size()) {
            const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(s[i + 2]);
            if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
                const uint32_t cp = ((b0 & 0x0Fu) << 12) | ((b1 & 0x3Fu) << 6) | (b2 & 0x3Fu);
                out.push_back(Cp{cp, i, i + 3});
                i += 3;
            } else {
                out.push_back(Cp{0xFFFDu, i, i + 1});
                ++i;
            }
        } else if ((b0 & 0xF8u) == 0xF0u && i + 3 < s.size()) {
            const uint8_t b1 = static_cast<uint8_t>(s[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(s[i + 2]);
            const uint8_t b3 = static_cast<uint8_t>(s[i + 3]);
            if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
                const uint32_t cp = ((b0 & 0x07u) << 18) | ((b1 & 0x3Fu) << 12) |
                                    ((b2 & 0x3Fu) << 6) | (b3 & 0x3Fu);
                out.push_back(Cp{cp, i, i + 4});
                i += 4;
            } else {
                out.push_back(Cp{0xFFFDu, i, i + 1});
                ++i;
            }
        } else {
            out.push_back(Cp{0xFFFDu, i, i + 1});
            ++i;
        }
    }
    return out;
}

bool IsInvisibleOrCombining(uint32_t cp) {
    if (cp == 0x00ADu || cp == 0xFEFFu) return true;
    if (cp >= 0x200Bu && cp <= 0x200Fu) return true;
    if (cp >= 0x202Au && cp <= 0x202Eu) return true;
    if (cp >= 0x2060u && cp <= 0x206Fu) return true;
    if (cp >= 0x0300u && cp <= 0x036Fu) return true;
    if (cp >= 0x0483u && cp <= 0x0489u) return true;
    return false;
}

bool IsWhitespace(uint32_t cp) {
    return cp == ' ' || cp == '\t' || cp == '\r' || cp == '\n' || cp == 0x00A0u;
}

bool IsCyrillicLetter(uint32_t cp) {
    return (cp >= 0x0410u && cp <= 0x044Fu) || cp == 0x0401u || cp == 0x0451u ||
           cp == 0x0404u || cp == 0x0454u || cp == 0x0406u || cp == 0x0456u ||
           cp == 0x0407u || cp == 0x0457u || cp == 0x0490u || cp == 0x0491u;
}

bool IsAsciiAlphaNum(uint32_t cp) {
    return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') || (cp >= '0' && cp <= '9');
}

bool IsLeetSymbol(uint32_t cp) {
    return cp == '@' || cp == '$' || cp == '!';
}

bool IsWordChar(uint32_t cp) {
    return IsCyrillicLetter(cp) || IsAsciiAlphaNum(cp) || IsLeetSymbol(cp);
}

uint32_t ToLowerBasic(uint32_t cp) {
    if (cp >= 'A' && cp <= 'Z') return cp + 32u;
    if (cp >= 0x0410u && cp <= 0x042Fu) return cp + 32u;  // А-Я -> а-я
    if (cp == 0x0401u) return 0x0451u;                     // Ё -> ё
    if (cp == 0x0404u) return 0x0454u;                     // Є -> є
    if (cp == 0x0406u) return 0x0456u;                     // І -> і
    if (cp == 0x0407u) return 0x0457u;                     // Ї -> ї
    if (cp == 0x0490u) return 0x0491u;                     // Ґ -> ґ
    return cp;
}

void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

std::string NormalizeCyrillic(const std::vector<Cp>& cps, const std::vector<size_t>& letterIndices,
                              bool uAsI, bool nAsP) {
    std::string raw;
    uint32_t prev = 0;
    for (size_t idx : letterIndices) {
        const uint32_t lc = ToLowerBasic(cps[idx].cp);
        uint32_t mapped = 0;
        switch (lc) {
            case 0x0451u: mapped = 0x0435u; break;  // ё -> е
            case 0x0439u: mapped = 0x0438u; break;  // й -> и
            case 0x0454u: mapped = 0x0435u; break;  // є -> е
            case 0x0456u:
            case 0x0457u: mapped = 0x0438u; break;  // і, ї -> и
            case 0x0491u: mapped = 0x0433u; break;  // ґ -> г
            case 'a': case '@': mapped = 0x0430u; break;  // а
            case 'b': case '6': mapped = 0x0431u; break;  // б
            case 'v':           mapped = 0x0432u; break;  // в
            case 'g':           mapped = 0x0433u; break;  // г
            case 'd':           mapped = 0x0434u; break;  // д
            case 'e':           mapped = 0x0435u; break;  // е
            case '3':           mapped = 0x0437u; break;  // з
            case 'i': case '1': case '!': mapped = 0x0438u; break;  // и
            case 'k':           mapped = 0x043Au; break;  // к
            case 'l':           mapped = 0x043Bu; break;  // л
            case 'm':           mapped = 0x043Cu; break;  // м
            case 'n':           mapped = nAsP ? 0x043Fu : 0x043Du; break;  // п или н
            case 'o': case '0': mapped = 0x043Eu; break;  // о
            case 'p':           mapped = 0x0440u; break;  // р
            case 'r':           mapped = 0x0440u; break;  // р
            case 'c': case '$': mapped = 0x0441u; break;  // с
            case 't':           mapped = 0x0442u; break;  // т
            case 'y':           mapped = 0x0443u; break;  // у
            case 'u':           mapped = uAsI ? 0x0438u : 0x0443u; break;  // и или у
            case 'f':           mapped = 0x0444u; break;  // ф
            case 'x': case 'h': mapped = 0x0445u; break;  // х
            case '4':           mapped = 0x0447u; break;  // ч
            default:
                if (lc >= 0x0430u && lc <= 0x044Fu) mapped = lc;
                break;
        }
        if (mapped == 0 || mapped == prev) continue;
        prev = mapped;
        AppendUtf8(raw, mapped);
    }
    return raw;
}

std::string NormalizeLatin(const std::vector<Cp>& cps, const std::vector<size_t>& letterIndices) {
    std::string raw;
    char prev = 0;
    for (size_t idx : letterIndices) {
        const uint32_t lc = ToLowerBasic(cps[idx].cp);
        char c = 0;
        switch (lc) {
            case '0': c = 'o'; break;
            case '1': case '!': c = 'i'; break;
            case '3': c = 'e'; break;
            case '4': case '@': c = 'a'; break;
            case '5': case '$': c = 's'; break;
            case '7': c = 't'; break;
            case '9': c = 'y'; break;
            default:
                if (lc >= 'a' && lc <= 'z') c = static_cast<char>(lc);
                break;
        }
        if (c == 0 || c == prev) continue;
        prev = c;
        raw.push_back(c);
    }
    return raw;
}

bool ContainsAny(std::string_view haystack, const char* const* list, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (haystack.find(list[i]) != std::string_view::npos) return true;
    }
    return false;
}

bool EqualsAny(std::string_view word, const char* const* list, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        if (word == list[i]) return true;
    }
    return false;
}

bool StartsWithAny(std::string_view word, const char* const* list, size_t count) {
    for (size_t i = 0; i < count; ++i) {
        const size_t len = std::strlen(list[i]);
        if (word.size() >= len && word.substr(0, len) == list[i]) return true;
    }
    return false;
}

bool IsCyrillicProfanity(std::string_view w) {
    if (w.empty()) return false;

    static constexpr const char* kWhitelist[] = {
        "страху", "застрах", "подстрах", "перестрах", "психу",
        "скипидар", "педиатр", "педикюр", "велосипедик", "мопедик", "логопедик", "энциклопедик",
        "стебл", "колебл", "потребл", "употребл", "истребл", "гребл", "мебел",
        "хлеб", "ребен", "тебя", "себя", "небо", "серебр", "волшеб", "лебед",
        "жидк", "ожид", "сожид", "хачапур", "команд", "мандат", "мандарин",
        "сукно", "барсук", "рисунок", "сучок",
        "оскорбл", "корабл", "ансамбл", "журавл", "рубл", "дубл", "сабл", "грабл",
        "углубл", "ослабл", "расслабл", "прибавл", "добавл", "заставл", "оставл",
    };
    if (ContainsAny(w, kWhitelist, sizeof(kWhitelist) / sizeof(kWhitelist[0]))) return false;

    static constexpr const char* kExact[] = {
        "бля", "хер", "чмо", "жид", "хач", "манда", "сука", "суки", "суку", "сукои",
        "сучк", "хуле", "хуля", "хули", "епт", "епта",
    };
    if (EqualsAny(w, kExact, sizeof(kExact) / sizeof(kExact[0]))) return true;

    static constexpr const char* kPrefixes[] = {
        "бляд", "блять", "блят", "бляц", "бляж", "бляш", "бляди", "бляду",
        "сука", "суки", "суку", "сучар", "сучк", "сучь", "сучии",
        "жиды", "жидов", "жидяр", "хачи", "хачик", "чмошн",
    };
    if (StartsWithAny(w, kPrefixes, sizeof(kPrefixes) / sizeof(kPrefixes[0]))) return true;

    static constexpr const char* kSubstrings[] = {
        "хуи", "хуя", "хуе", "хую", "наху", "поху", "оху", "аху", "заху", "доху", "неху", "схуя",
        "пизд", "пздц",
        "ебал", "ебат", "ебан", "ебар", "ебаш", "ебен", "ебис", "ебит",
        "ебла", "ебло", "еблу", "еблы", "ебли", "ебну", "ебот", "ебуч", "ебун", "ебыр", "ебет",
        "заеб", "наеб", "проеб", "выеб", "уеб", "сьеб", "съеб", "отьеб", "отъеб",
        "подьеб", "подъеб", "разьеб", "разъеб", "перееб", "доеб", "поеб", "долбоеб", "долбаеб",
        "мудоеб", "мозгоеб", "остоеб", "ебтво",
        "выбляд", "побляд", "убляд", "разбляд",
        "пидор", "пидар", "пидр", "пидри", "педик", "педерас", "педри",
        "мудак", "мудач", "мудил", "мудло", "мудозвон",
        "гондон", "гандон", "шлюх", "шлюш", "залуп", "ублюд",
        "дроч", "мраз", "гнид",
        "нигер", "ниггер", "нигга", "чурк", "хохл", "хохол", "кацап", "москал", "пиндос",
    };
    return ContainsAny(w, kSubstrings, sizeof(kSubstrings) / sizeof(kSubstrings[0]));
}

bool IsLatinProfanity(std::string_view w) {
    if (w.empty()) return false;

    static constexpr const char* kWhitelist[] = {
        "peacock", "cocktail", "cockpit", "hancock", "woodcock", "cockroach",
        "shuttlecock", "stopcock", "dickens", "scunthorpe", "suck", "class",
        "passion", "assess", "assist", "assign", "asset", "passing",
    };
    if (ContainsAny(w, kWhitelist, sizeof(kWhitelist) / sizeof(kWhitelist[0]))) return false;

    static constexpr const char* kExact[] = {
        "fag", "fags", "kys", "blya", "xui", "hui", "huy", "xyi", "xyu", "xep", "chmo",
    };
    if (EqualsAny(w, kExact, sizeof(kExact) / sizeof(kExact[0]))) return true;

    static constexpr const char* kSubstrings[] = {
        "fuck", "fuk", "fck", "fvck", "phuck",
        "shit", "bitch", "cunt", "nigger", "nigga", "niga",
        "faggot", "whore", "slut", "cock", "dick", "pussy",
        "asshole", "bastard", "retard",
        "cyka", "suka", "syka", "blyat", "blyad", "pidor", "pidar", "pidr", "pedik",
        "eblan", "ebat", "ebal", "ebanut", "ueban", "zaeb", "naeb", "proeb", "dolboeb",
        "gandon", "gondon", "mudak", "zalupa", "shluha", "shlyuha", "pizd",
        "gnida", "churka", "hohol", "kacap", "moskal", "pindos",
    };
    return ContainsAny(w, kSubstrings, sizeof(kSubstrings) / sizeof(kSubstrings[0]));
}

bool CheckMatch(const std::vector<Cp>& cps, const std::vector<size_t>& letterIndices) {
    if (letterIndices.size() < 3) return false;

    bool hasCyr = false;
    bool hasLat = false;
    for (size_t idx : letterIndices) {
        const uint32_t cp = cps[idx].cp;
        if (IsCyrillicLetter(cp)) hasCyr = true;
        else if (IsAsciiAlphaNum(cp) || IsLeetSymbol(cp)) hasLat = true;
    }

    if (hasCyr) {
        const std::string c0 = NormalizeCyrillic(cps, letterIndices, false, false);
        if (IsCyrillicProfanity(c0)) return true;
        const std::string c1 = NormalizeCyrillic(cps, letterIndices, true, true);
        if (c1 != c0 && IsCyrillicProfanity(c1)) return true;
        const std::string c2 = NormalizeCyrillic(cps, letterIndices, true, false);
        if (c2 != c0 && c2 != c1 && IsCyrillicProfanity(c2)) return true;
    }
    if (hasLat && !hasCyr) {
        const std::string lat = NormalizeLatin(cps, letterIndices);
        if (IsLatinProfanity(lat)) return true;
    }
    return false;
}

struct Token {
    std::vector<size_t> letterIndices;
    bool                hasSpaceBefore = false;
};

void ApplyMask(const std::vector<size_t>& letterIndices, bool hasSeparatorsInside,
               std::vector<bool>& maskFlags) {
    const size_t n = letterIndices.size();
    if (n == 0) return;

    size_t keepFront = 1;
    bool   keepBack  = true;
    if (n <= 2) {
        keepFront = 0;
        keepBack  = false;
    } else if (n == 3) {
        keepFront = 1;
        keepBack  = false;  // х** / б**
    } else if (n == 4 || hasSeparatorsInside) {
        keepFront = 1;
        keepBack  = true;   // с**а / f**k / п*******р
    } else {
        keepFront = 2;      // пи**р / бл**ь
        keepBack  = true;
    }

    for (size_t k = 0; k < n; ++k) {
        const bool keep = (k < keepFront) || (keepBack && k + 1 == n);
        if (!keep) maskFlags[letterIndices[k]] = true;
    }

    if (hasSeparatorsInside) {
        const size_t lo = letterIndices.front();
        const size_t hi = letterIndices.back();
        for (size_t pos = lo + 1; pos < hi; ++pos) {
            maskFlags[pos] = true;
        }
    }
}

}  // namespace

CensorMode ParseCensorMode(std::string_view token) {
    if (token == "mask") return CensorMode::Mask;
    return CensorMode::Off;
}

std::string CensorText(std::string_view utf8, CensorMode mode) {
    if (mode == CensorMode::Off || utf8.empty()) return std::string(utf8);

    const std::vector<Cp> cps = DecodeUtf8(utf8);
    if (cps.empty()) return std::string(utf8);

    std::vector<Token> tokens;
    Token cur;
    bool sawSpace = true;

    for (size_t i = 0; i < cps.size(); ++i) {
        const uint32_t cp = cps[i].cp;
        if (IsInvisibleOrCombining(cp)) continue;
        if (IsWordChar(cp)) {
            if (cur.letterIndices.empty()) cur.hasSpaceBefore = sawSpace;
            cur.letterIndices.push_back(i);
            sawSpace = false;
        } else {
            if (!cur.letterIndices.empty()) {
                tokens.push_back(std::move(cur));
                cur = Token{};
            }
            if (IsWhitespace(cp)) sawSpace = true;
        }
    }
    if (!cur.letterIndices.empty()) tokens.push_back(std::move(cur));

    std::vector<bool> maskFlags(cps.size(), false);

    for (const Token& tok : tokens) {
        if (CheckMatch(cps, tok.letterIndices)) {
            ApplyMask(tok.letterIndices, false, maskFlags);
        }
    }

    size_t t = 0;
    while (t < tokens.size()) {
        std::vector<size_t> joined = tokens[t].letterIndices;
        size_t endT = t;
        while (endT + 1 < tokens.size()) {
            const Token& next = tokens[endT + 1];
            const bool noSpaceChain = !next.hasSpaceBefore &&
                                      tokens[endT].letterIndices.size() <= 3 &&
                                      next.letterIndices.size() <= 3;
            const bool shortSpacedChain = next.hasSpaceBefore &&
                                          tokens[endT].letterIndices.size() <= 2 &&
                                          next.letterIndices.size() <= 2;
            if (!noSpaceChain && !shortSpacedChain) break;
            ++endT;
            joined.insert(joined.end(), next.letterIndices.begin(), next.letterIndices.end());
            if (joined.size() >= 18) break;
        }

        if (endT > t && CheckMatch(cps, joined)) {
            ApplyMask(joined, true, maskFlags);
            t = endT + 1;
        } else {
            ++t;
        }
    }

    std::string out;
    out.reserve(utf8.size());
    for (size_t i = 0; i < cps.size(); ++i) {
        if (maskFlags[i]) {
            out.push_back('*');
        } else {
            out.append(utf8.substr(cps[i].byteStart, cps[i].byteEnd - cps[i].byteStart));
        }
    }
    return out;
}

}  // namespace coop::text