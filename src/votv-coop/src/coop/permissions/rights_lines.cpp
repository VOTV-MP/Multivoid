// coop/permissions/rights_lines.cpp -- see coop/permissions/rights_lines.h.

#include "coop/permissions/rights_lines.h"

namespace coop::permissions::rights {

uint32_t ToldBits() {
    uint32_t bits = 0;
    for (const Line& line : kLines)
        if (line.phrase) bits |= BitOf(line);
    return bits;
}

uint32_t UsualBits() {
    uint32_t bits = 0;
    for (const Line& line : kLines)
        if (line.phrase && line.usual == Usual::Yes) bits |= BitOf(line);
    return bits;
}

Change ChangeOf(uint32_t before, uint32_t after) {
    const uint32_t told = ToldBits();
    return {after & ~before & told, before & ~after & told};
}

const Line* Find(std::string_view token) {
    for (const Line& line : kLines)
        if (token == line.token) return &line;
    return nullptr;
}

const Line* OfNode(std::string_view node) {
    for (const Line& line : kLines)
        if (line.phrase && node == line.node) return &line;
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
