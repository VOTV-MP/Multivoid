// l10n/language_names.cpp -- see LanguageName in l10n/l10n.h. Each language is named in itself, so it is the same text in every
// interface language and is never looked up: a player who cannot read the interface still finds their own language in a list.

#include "l10n/l10n.h"

#include <cstring>

namespace l10n {
namespace {

struct Named {
    const char*    tag;
    const wchar_t* name;
};

// English, the source language, and the tags the translation guide (locale/README.md) names. The characters are written as escapes so that the file's encoding
// cannot change them.
constexpr Named kNames[] = {
    {"en", L"English"},
    {"zh_CN", L"\u4e2d\u6587 (\u7b80\u4f53)"},
    {"zh_TW", L"\u4e2d\u6587 (\u7e41\u9ad4)"},
    {"ja", L"\u65e5\u672c\u8a9e"},
    {"ko", L"\ud55c\uad6d\uc5b4"},
    {"de", L"Deutsch"},
    {"fr", L"Fran\u00e7ais"},
    {"es", L"Espa\u00f1ol"},
    {"it", L"Italiano"},
    {"pt_BR", L"Portugu\u00eas (Brasil)"},
    {"pt", L"Portugu\u00eas"},
    {"ru", L"\u0420\u0443\u0441\u0441\u043a\u0438\u0439"},
    {"uk", L"\u0423\u043a\u0440\u0430\u0457\u043d\u0441\u044c\u043a\u0430"},
    {"pl", L"Polski"},
    {"cs", L"\u010ce\u0161tina"},
    {"nl", L"Nederlands"},
    {"sv", L"Svenska"},
    {"tr", L"T\u00fcrk\u00e7e"},
    {"hu", L"Magyar"},
};

}  // namespace

const wchar_t* LanguageName(const char* tag) {
    if (!tag) return nullptr;
    for (const Named& n : kNames)
        if (std::strcmp(tag, n.tag) == 0) return n.name;
    return nullptr;
}

}  // namespace l10n
