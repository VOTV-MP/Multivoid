// coop/permissions/rights_lines.cpp -- see coop/permissions/rights_lines.h.

#include "coop/permissions/rights_lines.h"

namespace coop::permissions::rights {

const Line* Find(std::string_view token) {
    for (const Line& line : kLines)
        if (token == line.token) return &line;
    return nullptr;
}

std::string Tokens() {
    std::string out;
    for (const Line& line : kLines) {
        if (!out.empty()) out += ", ";
        out += line.token;
    }
    return out;
}

}  // namespace coop::permissions::rights
