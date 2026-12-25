// coop/comms/chat_resolve.cpp -- see coop/comms/chat_resolve.h.

#include "coop/comms/chat_resolve.h"

namespace coop::chat_resolve {

using coop::chat_channels::Channel;
using coop::chat_channels::Table;

Target Resolve(const Table& table, std::string_view text, uint16_t openTab) {
    if (!text.empty() && text.front() == '/') return {true, 0, text};
    const Channel& main = table.rows.front();
    for (const Channel& row : table.rows)
        if (row.id == openTab && row.id != main.id) return {false, row.id, text};

    const size_t at = text.find_first_not_of(' ');
    if (at != std::string_view::npos) {
        for (const Channel& row : table.rows) {
            if (row.sign == 0 || row.sign != text[at]) continue;
            std::string_view rest = text.substr(at + 1);
            const char unsaid[] = {row.sign, ' '};
            if (rest.find_first_not_of(std::string_view(unsaid, sizeof(unsaid))) == std::string_view::npos) break;
            rest.remove_prefix(rest.find_first_not_of(' '));
            return {false, row.id, rest};
        }
    }
    return {false, main.id, text};
}

}  // namespace coop::chat_resolve
