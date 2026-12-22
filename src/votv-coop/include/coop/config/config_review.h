// coop/config/config_review.h -- the config review: the boot-time file-versus-schema sweep and the findings it keeps,
// which the Settings file dialog (ui/settings_check_dialog) says at the main menu.
//
// The sweep validates the ini FILE (and the set env twins) against the registry schema -- statically, off each row's
// kind -- so even never-read gated keys (desk_diag_ms behind desk_diag) get their verdicts. It REPORTS, never rewrites;
// the in-memory default substitution still happens at each read site, except on a fail-closed row, whose reader refuses
// what the row governs instead (config_registry::Row::failClosed). The only write is the player's Tidy up, through
// config's guarded file ops.

#pragma once

#include <string>
#include <vector>

namespace coop::config { enum class IniFault : unsigned char; }

namespace coop::config_review {

struct Row {
    enum class Type {
        Rejected,            // garbage value -> the default, or on a fail-closed row a refusal
        Unknown,             // key not in the registry (dead ui.font=..., typos)
        DuplicateDormant,    // N>1 differing values; winner = the first line
        IdentityNotDurable,  // the skin is session-only this launch
        IniUnreadable,       // this sweep's read, or an earlier read this launch, hit UNREADABLE
    };
    Type type = Type::Rejected;
    std::string key;         // Rejected/Unknown/DuplicateDormant
    std::string envVar;      // Rejected: the env var the value came from; empty when it came from multivoid.ini
    std::string value;       // Rejected/Unknown: the offending raw value
    std::string reason;      // Rejected: why it was rejected. Unknown: where a retired key's setting went, else empty
    bool failClosed = false; // Rejected: the row refuses what it governs, no default stands in
    std::string overriddenBy;  // Rejected, an ini line: the set env twin that shadows it
    std::vector<std::string> values;  // DuplicateDormant: every line's value, the first one in use
    coop::config::IniFault fault{};   // IniUnreadable: why, as the read that raised it found it
    bool unreadableNow = false;       // IniUnreadable: this sweep's own read failed
};

// Run the file-vs-schema sweep and (re)fill the findings. At launch (harness, after the skin mint, so the post-mint file
// state is what gets reviewed) and again after a tidy. Any thread.
void RunBootSweep();

// The findings of the last sweep. Any thread.
void GetSnapshot(std::vector<Row>& out);

// The player's Tidy up: the reformat of multivoid.ini (coop::config::ReformatLiveIni) and, when it was written, the sweep
// again, so the findings are what remains. `fault` says why an unreadable file refused the reformat.
struct ReformatOutcome {
    bool ok = false;
    int collapsed = 0, placed = 0, retired = 0;
    coop::config::IniFault fault{};
};
ReformatOutcome ReformatNow();

// [dev] For the settings-check drill: the sweep and the tidy work on the file at `path` instead of multivoid.ini, until
// this is called with an empty path. `keepDiffering` makes the tidy leave a differing duplicate as it was (the drill's
// red arm). Any thread.
void DevUseFile(const std::wstring& path, bool keepDiffering);

}  // namespace coop::config_review
