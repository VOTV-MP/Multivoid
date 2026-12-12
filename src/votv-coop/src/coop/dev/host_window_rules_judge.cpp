// coop/dev/host_window_rules_judge.cpp -- see coop/dev/host_window_rules_judge.h.

#include "coop/dev/host_window_rules_judge.h"

#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/engine/gvas_meta.h"
#include "ue_wrap/engine/save_browser.h"
#include "ue_wrap/world/game_rules.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace coop::dev::host_window_rules_judge {
namespace {

namespace RV = coop::rig_verdict;
namespace GM = ue_wrap::gvas_meta;
namespace GR = ue_wrap::game_rules;
namespace SB = ue_wrap::save_browser;

// The one top-level property the rules write is allowed to change: the saved rules.
constexpr const wchar_t* kRulesProperty = L"localGameRules";

bool       g_armed = false;
Run        g_run;
ConcludeFn g_conclude = nullptr;
std::vector<GM::TopProperty> g_before;   // the file's top-level properties before the write
std::vector<GR::RuleField>   g_orig;     // the save's own rules before the write
std::wstring g_newSlot;                  // a new game's slot, as the writer reported it
bool       g_writeSeen = false;          // the writer reported a rules write
bool       g_writeSaved = false;         // ...and SaveGameToSlot took it

std::wstring FilePath(const std::wstring& slot) { return SB::SaveGamesDir() + slot + L".sav"; }

const GR::RuleField* Find(const std::vector<GR::RuleField>& v, const std::string& key) {
    for (const GR::RuleField& f : v)
        if (f.key == key) return &f;
    return nullptr;
}

// A property that one file has and the other lacks is the same property when the file that has it holds the class default:
// the game's save is a DELTA against the class default (a tag whose value is the default is not written), and its own rules
// editor (ui_saveSlots.rulesSaved: LoadGameFromSlot, set localGameRules, SaveGameToSlot, ui_saveSlots.cpp:795-797 and :864)
// re-saves the same way, so it drops the same tags; loading puts the default back, so no data changes. Judged by value
// against the saveSlot_C default object for Int, Float, Bool, plain Byte, Str and Name. One object reference is a known drop,
// and only in the DROPPED direction (in the original file, gone from the rewritten one): the save's `GameMode`, which a save
// written in a world holds as the path of that world's gamemode actor (measured on the rig's own save; its class default is
// null). A reference into a level (the path holds ":PersistentLevel") can only resolve with that level loaded, so the menu's
// load reads it as null and the re-save drops it. Any other name, an object reference ADDED to the rewritten file, any other
// type, and any differing value is a FAIL. Each tolerated property is named once in the log.
bool SameAsDefault(const GM::TopProperty& p, const char* where, bool dropped) {
    std::string why;
    const SB::DefaultCmp cmp = SB::CompareToSlotDefault(p.name, p.type, p.bytes);
    if (cmp == SB::DefaultCmp::Equal) {
        why = "equals the class default";
    } else if (dropped && cmp == SB::DefaultCmp::Unjudged && p.type == L"ObjectProperty" && p.name == L"GameMode") {
        std::wstring path;
        if (!GM::DecodeFString(p.bytes, path) || path.find(L":PersistentLevel") == std::wstring::npos) return false;
        why = "is a reference into a level (" + coop::text::ToUtf8(path) + "), null once the menu loads it";
    } else {
        return false;
    }
    static std::vector<std::wstring> said;
    if (std::find(said.begin(), said.end(), p.name) == said.end()) {
        said.push_back(p.name);
        UE_LOGI("host-window-rules: '%s' (%s) is absent %s, and the file that has it %s: the game's delta save drops it, "
                "as its own rules editor does", coop::text::ToUtf8(p.name).c_str(), coop::text::ToUtf8(p.type).c_str(), where,
                why.c_str());
    }
    return true;
}

// What a property that differs differs in, for the log only: the count of differing bytes (and how many of them are a
// letter's case flipped), and the first four places, at least sixteen bytes apart, with eight bytes of context on each side of
// the first differing byte, hex and text, before and after. Nothing here judges: a mismatch is still the verdict's FAIL.
void LogDifference(const std::string& name, const GM::TopProperty& before, const GM::TopProperty& after) {
    const std::vector<uint8_t>& x = before.bytes;
    const std::vector<uint8_t>& y = after.bytes;
    const size_t common = std::min(x.size(), y.size());
    size_t differing = 0, caseOnly = 0;
    std::vector<size_t> places;
    for (size_t i = 0; i < common; ++i) {
        if (x[i] == y[i]) continue;
        ++differing;
        const bool letters = std::isalpha(x[i]) && std::isalpha(y[i]);
        if (letters && (x[i] ^ y[i]) == 0x20) ++caseOnly;
        if (places.size() < 4 && (places.empty() || i >= places.back() + 16)) places.push_back(i);
    }
    UE_LOGW("host-window-rules: '%s' (%ls): %zu byte(s) differ in the first %zu (%zu of them a letter's case), sizes %zu then %zu%s",
            name.c_str(), after.type.c_str(), differing, common, caseOnly, x.size(), y.size(),
            before.type != after.type ? ", and the types differ" : "");
    const auto window = [](const std::vector<uint8_t>& v, size_t at, std::string& hex, std::string& text) {
        const size_t lo = at >= 8 ? at - 8 : 0;
        char one[4];
        for (size_t k = lo; k < lo + 16 && k < v.size(); ++k) {
            std::snprintf(one, sizeof(one), "%02x ", static_cast<unsigned>(v[k]));
            hex += one;
            text.push_back(std::isprint(v[k]) ? static_cast<char>(v[k]) : '.');
        }
    };
    for (const size_t at : places) {
        std::string hb, tb, ha, ta;
        window(x, at, hb, tb);
        window(y, at, ha, ta);
        UE_LOGW("host-window-rules:   at %zu: before [%s] \"%s\"  after [%s] \"%s\"", at, hb.c_str(), tb.c_str(), ha.c_str(),
                ta.c_str());
    }
}

// Whether a property that differs differs ONLY in the case of FName characters. An FName compares without regard to case
// and the engine writes the spelling its name table registered first in this process, so a save loaded and saved by another
// process can carry `broomtable` where the first had `broomTable`: the name is the same, and nothing is lost. Every differing
// byte must be an ASCII letter equal to the other file's ignoring case, and lie inside the characters of a NameProperty value
// (a NameProperty's string, or a string of an ArrayProperty of NameProperty), found by walking the tag stream
// (gvas_meta::NameValueRanges); a byte the walk cannot attribute to one stays a difference. A StrProperty or a TextProperty
// whose case changed is data, and is never in those ranges. `flips` gets the bytes counted.
bool OnlyNameCase(const GM::TopProperty& before, const GM::TopProperty& after, size_t& flips) {
    flips = 0;
    if (before.type != after.type || before.inner != after.inner || before.bytes.size() != after.bytes.size()) return false;
    const std::vector<GM::ByteRange> names = GM::NameValueRanges(before);
    if (names.empty()) return false;
    for (size_t i = 0; i < before.bytes.size(); ++i) {
        const uint8_t x = before.bytes[i], y = after.bytes[i];
        if (x == y) continue;
        if (!std::isalpha(x) || !std::isalpha(y) || std::tolower(x) != std::tolower(y)) return false;
        // The last range that begins at or before this byte, and whether the byte is inside it.
        const auto next = std::upper_bound(names.begin(), names.end(), i,
                                           [](size_t at, const GM::ByteRange& r) { return at < r.begin; });
        if (next == names.begin() || i >= (next - 1)->end) return false;
        ++flips;
    }
    return flips > 0;
}

// The first top-level property but the rules that is not the same in both files, said in words; empty when
// every one is.
std::string FirstDifference(const std::vector<GM::TopProperty>& before, const std::vector<GM::TopProperty>& after) {
    for (const GM::TopProperty& b : before) {
        if (b.name == kRulesProperty) continue;
        const auto it = std::find_if(after.begin(), after.end(),
                                     [&](const GM::TopProperty& a) { return a.name == b.name; });
        const std::string name = coop::text::ToUtf8(b.name);
        if (it == after.end()) {
            if (SameAsDefault(b, "from the rewritten file", /*dropped=*/true)) continue;
            return "'" + name + "' is gone from the rewritten file";
        }
        if (it->type != b.type || it->bytes != b.bytes) {
            LogDifference(name, b, *it);
            size_t flips = 0;
            if (OnlyNameCase(b, *it, flips)) {
                static std::vector<std::wstring> said;   // once per property
                if (std::find(said.begin(), said.end(), b.name) == said.end()) {
                    said.push_back(b.name);
                    UE_LOGI("host-window-rules: '%s': %zu name-case byte(s), FName compares ignore case", name.c_str(), flips);
                }
                continue;
            }
            char what[96];
            std::snprintf(what, sizeof(what), " differs (%zu bytes, then %zu)", b.bytes.size(), it->bytes.size());
            return "'" + name + "'" + what;
        }
    }
    for (const GM::TopProperty& a : after) {
        if (a.name == kRulesProperty) continue;
        const bool had = std::any_of(before.begin(), before.end(),
                                     [&](const GM::TopProperty& b) { return b.name == a.name; });
        if (had || SameAsDefault(a, "from the original file", /*dropped=*/false)) continue;
        return "'" + coop::text::ToUtf8(a.name) + "' was added to the rewritten file";
    }
    return {};
}

// The save put back as it was: an existing save's own rules written back with the same writer (which also takes
// back the red arm's change to Points, when its write happened), or the new game's slot deleted. Said in the log.
// The rules go back as the text of their original values, floats at nine digits (SerializeRuleValue), which read back as
// the same float, so the restored rules are the original bits. Every other property goes through the game's own load and
// save: the file check shows, when it ran and passed, that a rules write leaves them as they were apart from the drops it
// tolerates (the class defaults, and `GameMode`), which stay dropped. On an INVALID or time-bound exit that check never
// ran, so nothing says the save came back as it was beyond its rules. The file is not restored byte for byte. True when
// nothing needed putting back or it was put back; false when the writer or the delete refused.
bool Restore() {
    const bool bumped = g_run.redField && g_writeSeen && g_writeSaved;
    SB::SetRulesWriteProbe(nullptr, bumped ? -1 : 0);   // nobody observes the restoring write
    bool ok = true;
    if (g_run.existing) {
        std::vector<std::pair<std::string, std::string>> original;
        for (const GR::RuleField& f : g_orig) original.emplace_back(f.key, GR::SerializeRuleValue(f));
        ok = SB::ApplyRulesToSlot(g_run.slot, original);
        UE_LOGI("host-window-rules: the save '%ls' put back with its original %zu rule(s) -- %s", g_run.slot.c_str(),
                original.size(), ok ? "done" : "REFUSED, the rig's save is left changed");
    } else if (!g_newSlot.empty()) {
        ok = SB::DeleteSlot(g_newSlot);
        UE_LOGI("host-window-rules: the new game's slot '%ls' deleted -- %s", g_newSlot.c_str(),
                ok ? "done" : "REFUSED, the rig is left with it");
    }
    SB::SetRulesWriteProbe(nullptr, 0);
    return ok;
}

// What a refused restore adds to the verdict line: the run cannot be trusted, and the next one must not start from a save
// this one changed.
constexpr const char* kRestoreRefusedNote = " [the save could not be put back, so the rig's save is left changed]";

// Cleans up and says the verdict, once. A restore that was refused makes the outcome INVALID, whatever it was.
void Conclude(RV::Outcome outcome, const std::string& said) {
    if (!g_armed) return;
    g_armed = false;
    std::string line = said;
    if (!Restore()) {
        outcome = RV::Outcome::Invalid;
        line += kRestoreRefusedNote;
    }
    if (g_conclude) g_conclude(outcome, line.c_str());
}

// The writer's report, right after SaveGameToSlot, on the game thread.
void OnRulesWritten(const std::wstring& slot, bool saved) {
    if (!g_armed) return;
    g_writeSeen = true;
    g_writeSaved = saved;
    if (!g_run.existing) {
        g_newSlot = slot;
        if (!saved) Conclude(RV::Outcome::Fail, "the new game's save could not be written with the rules chosen");
        return;
    }
    if (slot != g_run.slot) {
        UE_LOGW("host-window-rules: the writer reported '%ls', not the save the drill chose '%ls'; ignored",
                slot.c_str(), g_run.slot.c_str());
        return;
    }
    if (!saved) {
        Conclude(RV::Outcome::Fail, "the rules write was refused: SaveGameToSlot returned false");
        return;
    }
    std::vector<GM::TopProperty> after;
    if (!GM::ReadTopProperties(FilePath(slot), after)) {
        Conclude(RV::Outcome::Invalid, "the rewritten save file could not be read back");
        return;
    }
    const std::string diff = FirstDifference(g_before, after);
    if (!diff.empty()) {
        Conclude(RV::Outcome::Fail, "the rules write changed the save beyond its rules: " + diff);
        return;
    }
    UE_LOGI("host-window-rules: the rewritten file differs from the original in %ls only (%zu top-level properties "
            "compared)", kRulesProperty, g_before.size());
}

// What one copy of the rules holds against what the window set; empty when they agree.
std::string Mismatch(const std::vector<GR::RuleField>& rules, const char* which) {
    const GR::RuleField* b = Find(rules, g_run.boolKey);
    if (!b) return "the " + std::string(which) + " has no rule '" + g_run.boolKey + "'";
    if (b->bval != g_run.boolSet) {
        char said[160];
        std::snprintf(said, sizeof(said), "rule '%s' reads %d in the %s, the window set %d", g_run.boolKey.c_str(),
                      b->bval ? 1 : 0, which, g_run.boolSet ? 1 : 0);
        return said;
    }
    if (g_run.diffSet >= 0) {
        const GR::RuleField* d = Find(rules, "difficulty");
        if (!d) return std::string("the ") + which + " has no rule 'difficulty'";
        if (d->ival != g_run.diffSet) {
            char said[160];
            std::snprintf(said, sizeof(said), "rule 'difficulty' reads %d in the %s, the window set %d", d->ival, which,
                          g_run.diffSet);
            return said;
        }
    }
    return {};
}

}  // namespace

bool RestoreIfArmed(std::string& refusedNote) {
    if (!g_armed) return true;
    g_armed = false;
    if (Restore()) return true;
    refusedNote = kRestoreRefusedNote;
    return false;
}

bool Arm(const Run& run, ConcludeFn conclude, std::string& why) {
    g_run = run;
    g_conclude = conclude;
    g_before.clear();
    g_orig.clear();
    g_newSlot.clear();
    g_writeSeen = false;
    g_writeSaved = false;
    if (run.existing) {
        if (!SB::ReadSlotRules(run.slot, g_orig) || g_orig.empty()) {
            why = "the save's own rules could not be read before the write";
            return false;
        }
        if (!GM::ReadTopProperties(FilePath(run.slot), g_before)) {
            why = "the save file's top-level properties could not be read before the write";
            return false;
        }
    }
    SB::SetRulesWriteProbe(&OnRulesWritten, run.redField ? 1 : 0);
    g_armed = true;
    UE_LOGI("host-window-rules: armed -- %s '%ls', rule '%s' set to %d, difficulty %d, %zu top-level properties kept%s",
            run.existing ? "save" : "a new game", run.slot.c_str(), run.boolKey.c_str(), run.boolSet ? 1 : 0, run.diffSet,
            g_before.size(), run.redField ? " (red: the writer also moves Points)" : "");
    return true;
}

void OnHosting() {
    if (!g_armed) return;
    GR::Snapshot snap;
    if (!GR::ReadLocal(snap) || !snap.valid) {
        Conclude(RV::Outcome::Invalid, "the live rules could not be read once the host was up");
        return;
    }
    // The process copy is what the world runs under, the saved copy what the file holds; both must carry what was set.
    std::string bad = Mismatch(snap.fields, "rules in force");
    if (bad.empty() && snap.savedValid) bad = Mismatch(snap.saved, "saved copy");
    if (bad.empty() && g_run.diffSet >= 0) {
        // The process copy's byte, and the one the gamemode latched on its BeginPlay: a rules write that came after
        // the load leaves the second on the old value.
        const int forced = GR::ReadDifficulty();
        const int latched = GR::ReadLatchedDifficulty();
        char said[200];
        if (forced != g_run.diffSet) {
            std::snprintf(said, sizeof(said), "the difficulty in force reads %d, the window set %d", forced, g_run.diffSet);
            bad = said;
        } else if (latched != g_run.diffSet) {
            std::snprintf(said, sizeof(said), "the gamemode latched difficulty %d, the window set %d", latched,
                          g_run.diffSet);
            bad = said;
        }
    }
    if (!bad.empty()) {
        Conclude(RV::Outcome::Fail, bad);
        return;
    }
    if (g_run.existing && !g_writeSeen) {
        Conclude(RV::Outcome::Invalid, "the rules agree but the writer reported no write, so the file check did not run");
        return;
    }
    char said[256];
    std::snprintf(said, sizeof(said),
                  "rule '%s' = %d%s are in force in the world hosted from %s, and the file differed in its rules only",
                  g_run.boolKey.c_str(), g_run.boolSet ? 1 : 0,
                  g_run.diffSet >= 0 ? " and the difficulty set" : "", g_run.existing ? "the rewritten save" : "the new save");
    Conclude(RV::Outcome::Pass, said);
}

}  // namespace coop::dev::host_window_rules_judge
