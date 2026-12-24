// harness/autotest/autotest_config.cpp -- the config-corpus selftest (ini rework arc 1).
//
// Runs the REAL C++ lexer (coop/config selftest seams) over a corpus directory
// of ini files and prints one verdict line per (file, key) for BOTH value
// layers. Also proves the tri-state branches: ENOENT gives Absent, and an
// injected mid-stream failure gives Unreadable -- never a clean end, which
// would read as ABSENT downstream.
//
// It also drives the runtime layer (coop/config SetValue and its subscribers) on a scratch ini.
//
// SOLO, role-agnostic, no session and no settle needed (file ops, plus the runtime layer's
// checks 6 and 8, which each drain the game thread; check 6b, the refusal inside a subscriber,
// rides check 6's drain).
// Gated by env VOTVCOOP_RUN_CONFIG_SELFTEST="1". Only the listing of a folder of real ini files needs one named, by
// VOTVCOOP_CONFIG_CORPUS_DIR; every case that judges runs without it.

#include "harness/autotest.h"

#include "coop/config/config.h"
#include "coop/player_data/data_home.h"  // the example stands beside the live ini
#include "coop/config/config_selftest.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <string>
#include <vector>

namespace harness::autotest {
namespace {

namespace cfg = coop::config;

// Instrument scaffolding ONLY: which keys to query. The VERDICTS come from the
// real lexer via the selftest seams; this local split just enumerates distinct
// raw key spellings present in the file (first '=' cut, edge-trimmed).
std::string EnumKeyOf(const std::string& line) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos) return {};
    std::string k = line.substr(0, eq);
    const size_t b = k.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return {};
    const size_t e = k.find_last_not_of(" \t\r\n");
    return k.substr(b, e - b + 1);
}

std::string Narrow(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) s.push_back(c < 128 ? static_cast<char>(c) : '?');
    return s;
}

}  // namespace

void RunConfigSelftest() {
    int fail = 0;
    int cases = 0;   // every case judged; a group that cannot run is a failure, never a silent skip
    const std::string dirA = cfg::ReadEnv("VOTVCOOP_CONFIG_CORPUS_DIR");
    if (dirA.empty()) {
        UE_LOGI("config-selftest: VOTVCOOP_CONFIG_CORPUS_DIR unset -- no corpus is listed");
    } else {
        const std::wstring dir(dirA.begin(), dirA.end());
        WIN32_FIND_DATAW fd = {};
        HANDLE h = ::FindFirstFileW((dir + L"\\*.ini").c_str(), &fd);
        int files = 0;
        if (h != INVALID_HANDLE_VALUE) {
            do {
                const std::wstring path = dir + L"\\" + fd.cFileName;
                const std::string fileTag = Narrow(fd.cFileName);
                ++files;
                std::vector<std::string> lines;
                const int scan = cfg::SelftestListLines(path, lines);
                UE_LOGI("config-selftest: file=%s lines=%d scan=%d", fileTag.c_str(),
                        static_cast<int>(lines.size()), scan);
                // Raw line record (the non-key-line multiset check runs on these).
                for (size_t i = 0; i < lines.size(); ++i) {
                    std::string l = lines[i];
                    while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
                    UE_LOGI("config-selftest: file=%s line[%d]='%s'", fileTag.c_str(),
                            static_cast<int>(i), l.c_str());
                }
                // Distinct raw key spellings (+ lowercase twin when different, so a
                // case-variant line's visibility to each layer is on record).
                std::vector<std::string> keys;
                for (const auto& l : lines) {
                    std::string k = EnumKeyOf(l);
                    if (k.empty()) continue;
                    std::string lo = k;
                    std::transform(lo.begin(), lo.end(), lo.begin(),
                                   [](unsigned char c) { return static_cast<char>(::tolower(c)); });
                    for (const auto& cand : {k, lo})
                        if (std::find(keys.begin(), keys.end(), cand) == keys.end())
                            keys.push_back(cand);
                }
                for (const auto& k : keys) {
                    const cfg::IniSelftestRead r = cfg::SelftestReadValue(path, k.c_str());
                    const int flag = cfg::SelftestFlagTriState(path, k.c_str());
                    const std::string strRepr = r.found ? "'" + r.value + "'" : "ABSENT";
                    UE_LOGI("config-selftest: file=%s key='%s' str=%s scan=%d flag=%d",
                            fileTag.c_str(), k.c_str(), strRepr.c_str(), r.scan, flag);
                }
            } while (::FindNextFileW(h, &fd));
            ::FindClose(h);
        }
        if (files == 0) {
            UE_LOGW("config-selftest: corpus dir '%s' has no .ini files", dirA.c_str());
            ++fail;
        }
        // ENOENT discrimination: a nonexistent file must scan Absent(1), found=false.
        const cfg::IniSelftestRead nf =
            cfg::SelftestReadValue(dir + L"\\__no_such_file__.ini", "any");
        ++cases;
        if (nf.scan != 1 || nf.found) {
            UE_LOGW("config-selftest: FAIL absent-file check (scan=%d found=%d)", nf.scan,
                    nf.found ? 1 : 0);
            ++fail;
        } else {
            UE_LOGI("config-selftest: absent-file check ok (scan=1)");
        }
    }
    // Every case below writes its own file in the mod's folder and deletes it, so none of them waits for a corpus.
    const std::wstring dir = ue_wrap::paths::ModDataDir();
    if (dir.empty()) {
        UE_LOGW("config-selftest: no data folder -- the write, tidy, typed and catalog cases cannot run");
        ++fail;
    }
    // ---- T3 writer drills (design section 5, T3 row) -- on a file of its own, never the live ini.
    if (!dir.empty()) {
        const std::wstring wrk = dir + L"\\__write_drill__.ini";
        FILE* made = nullptr;
        if (_wfopen_s(&made, wrk.c_str(), L"w") == 0 && made) {
            const std::string longLine = "longline=" + std::string(371, 'x') + "\n";
            std::fputs("Player_Guid=11111111111111111111111111111111\nplayer_guid=33333333333333333333333333333333\n"
                       "dup.diff=first\ndup.diff=second\n", made);
            std::fputs(longLine.c_str(), made);
            std::fclose(made);
            std::vector<std::string> pre;
            cfg::SelftestListLines(wrk, pre);
            auto countCi = [&](const char* key) {
                std::vector<std::string> ls;
                cfg::SelftestListLines(wrk, ls);
                int n = 0;
                for (const auto& l : ls) {
                    const std::string k = EnumKeyOf(l);
                    if (!k.empty() && _stricmp(k.c_str(), key) == 0) ++n;
                }
                return n;
            };
            auto expect = [&](const char* what, bool ok) {
                ++cases;
                if (ok) UE_LOGI("config-selftest: T3 %s ok", what);
                else { UE_LOGW("config-selftest: T3 FAIL %s", what); ++fail; }
            };
            // Drill 1: ci-targeting + normalize. NOTE the key here is a CORPUS FIXTURE STRING, not
            // a live registry row -- `player_guid` is retired, and survives only as a note for an
            // ini that still carries the line. What is under test is the ini WRITE primitive's
            // case-insensitive first-occurrence targeting, which takes a raw key and knows nothing
            // about the registry; the fixture file supplies both spellings and that is all this
            // needs. The file has Player_Guid=... ABOVE player_guid=...; writing 'player_guid'
            // must edit the FIRST (case-variant) line in place with canonical spelling -- count
            // stays 2, read-back returns the new value from line 1.
            const char* newGuid = "22222222222222222222222222222222";
            expect("write player_guid returns true",
                   cfg::SelftestWriteValue(wrk, "player_guid", newGuid));
            expect("ci occurrence count still 2", countCi("player_guid") == 2);
            {
                std::vector<std::string> ls;
                cfg::SelftestListLines(wrk, ls);
                bool firstEdited = false;
                for (const auto& l : ls) {
                    const std::string k = EnumKeyOf(l);
                    if (!k.empty() && _stricmp(k.c_str(), "player_guid") == 0) {
                        firstEdited = (k == "player_guid") &&
                                      (l.find(newGuid) != std::string::npos);
                        break;  // the FIRST ci occurrence is the one under test
                    }
                }
                expect("authoritative line edited in place, canonical spelling", firstEdited);
                const cfg::IniSelftestRead rb = cfg::SelftestReadValue(wrk, "player_guid");
                expect("write-then-read same-line equality",
                       rb.found && rb.value == newGuid);
            }
            // Drill 2: N>1 duplicate -- edit-first, never move, count preserved.
            expect("write dup.diff returns true", cfg::SelftestWriteValue(wrk, "dup.diff", "third"));
            expect("dup.diff count still 2", countCi("dup.diff") == 2);
            {
                std::vector<std::string> ls;
                cfg::SelftestListLines(wrk, ls);
                int seen = 0;
                bool firstIsThird = false, secondIsSecond = false;
                for (const auto& l : ls) {
                    const std::string k = EnumKeyOf(l);
                    if (!k.empty() && _stricmp(k.c_str(), "dup.diff") == 0) {
                        ++seen;
                        if (seen == 1) firstIsThird = l.find("third") != std::string::npos;
                        if (seen == 2) secondIsSecond = l.find("second") != std::string::npos;
                    }
                }
                expect("dup.diff first=third second=untouched", firstIsThird && secondIsSecond);
            }
            // Drill 3: untouched long line survives byte-identical (the old
            // 512-chunk writer could splice it; design F31).
            {
                std::vector<std::string> post;
                cfg::SelftestListLines(wrk, post);
                bool longSurvived = false;
                for (const auto& l : pre)
                    if (l.rfind("longline=", 0) == 0)
                        for (const auto& p : post)
                            if (p == l) { longSurvived = true; break; }
                expect("380-char line byte-identical after writes", longSurvived);
            }
            // Drill 4: new key appends at EOF (arc-1 MOVE is inert by design).
            expect("write brand.new returns true", cfg::SelftestWriteValue(wrk, "brand.new", "1"));
            {
                std::vector<std::string> ls;
                cfg::SelftestListLines(wrk, ls);
                expect("brand.new appended as the last line",
                       !ls.empty() && ls.back().rfind("brand.new=1", 0) == 0);
            }
            ::DeleteFileW(wrk.c_str());
        } else {
            UE_LOGW("config-selftest: T3 drills skipped -- their file was not written");
            ++fail;
        }
    }

    // ---- arc-2 T3b/T4 drills: section placement, validation refusal, the
    // unified vocabulary -- on a synthetic HEADERED file (the skeleton shape).
    if (!dir.empty()) {
        const std::wstring wrk = dir + L"\\__headered_drill__.ini";
        {
            FILE* f = nullptr;
            if (_wfopen_s(&f, wrk.c_str(), L"w") == 0 && f) {
                std::fputs("; banner\n\n[net]\nnet.nick=Pelmentor\n\n[player]\n\n[ui]\n"
                           "\n[voice]\n\n[dev]\ndevkeys=1\nNAMEPLATE=0\n", f);
                std::fclose(f);
            }
        }
        auto expect = [&](const char* what, bool ok) {
            ++cases;
            if (ok) UE_LOGI("config-selftest: arc2 %s ok", what);
            else { UE_LOGW("config-selftest: arc2 FAIL %s", what); ++fail; }
        };
        auto lineIndexOf = [&](const char* prefix) {
            std::vector<std::string> ls;
            cfg::SelftestListLines(wrk, ls);
            for (size_t i = 0; i < ls.size(); ++i)
                if (ls[i].rfind(prefix, 0) == 0) return static_cast<int>(i);
            return -1;
        };
        auto fileText = [&] {
            std::vector<std::string> ls;
            cfg::SelftestListLines(wrk, ls);
            std::string all;
            for (const std::string& l : ls) all += l + '\n';
            return all;
        };
        // Drill A: NEW key inserts at its section end, not EOF ([ui] block).
        expect("write ui.netstats=1 returns true",
               cfg::SelftestWriteValue(wrk, "ui.netstats", "1"));
        {
            const int ui = lineIndexOf("[ui]");
            const int k = lineIndexOf("ui.netstats=1");
            const int voice = lineIndexOf("[voice]");
            expect("ui.netstats landed inside [ui]", ui >= 0 && k > ui && k < voice);
        }
        // Drill B: the MOVE -- NAMEPLATE=0 sits in [dev] (wrong section, N==1);
        // writing nameplate relocates the rewritten line under [player] with
        // canonical spelling.
        expect("write nameplate=1 returns true",
               cfg::SelftestWriteValue(wrk, "nameplate", "1"));
        {
            const int player = lineIndexOf("[player]");
            const int k = lineIndexOf("nameplate=1");
            const int ui = lineIndexOf("[ui]");
            expect("nameplate MOVED under [player], canonical spelling",
                   player >= 0 && k > player && k < ui && lineIndexOf("NAMEPLATE") < 0);
        }
        // Drill C: T3b refusal -- garbage on a typed row is never persisted.
        {
            std::vector<std::string> before;
            cfg::SelftestListLines(wrk, before);
            expect("write ui.netstats=banana REFUSED",
                   !cfg::SelftestWriteValue(wrk, "ui.netstats", "banana"));
            std::vector<std::string> after;
            cfg::SelftestListLines(wrk, after);
            expect("file unchanged after refusal", before == after);
            expect("write desk_diag_ms=99999999 (out of range) REFUSED",
                   !cfg::SelftestWriteValue(wrk, "desk_diag_ms", "99999999"));
        }
        // Drill E: a headered file whose LAST line has NO
        // trailing newline; a section insert into that last section must not
        // splice two lines into one.
        {
            FILE* f = nullptr;
            if (_wfopen_s(&f, wrk.c_str(), L"w") == 0 && f) {
                std::fputs("[net]\nnet.nick=Pelmentor\n\n[dev]\ndevkeys=1", f);  // no final \n
                std::fclose(f);
            }
            expect("write static_2nd_player=1 into newline-less [dev] returns true",
                   cfg::SelftestWriteValue(wrk, "static_2nd_player", "1"));
            const cfg::IniSelftestRead fc = cfg::SelftestReadValue(wrk, "static_2nd_player");
            const cfg::IniSelftestRead dk = cfg::SelftestReadValue(wrk, "devkeys");
            expect("no line splice: static_2nd_player=1 readable AND devkeys=1 intact",
                   fc.found && fc.value == "1" && dk.found && dk.value == "1");
        }
        // Drill F: a dotted key of [ui] gets section
        // placement too -- same SectionForKey as the reformat.
        {
            FILE* f = nullptr;
            if (_wfopen_s(&f, wrk.c_str(), L"w") == 0 && f) {
                std::fputs("[ui]\n\n[dev]\ndevkeys=1\n", f);
                std::fclose(f);
            }
            expect("write ui.chat.size=1.5 returns true",
                   cfg::SelftestWriteValue(wrk, "ui.chat.size", "1.5"));
            const int ui = lineIndexOf("[ui]");
            const int k = lineIndexOf("ui.chat.size=1.5");
            const int dev = lineIndexOf("[dev]");
            expect("dotted key landed inside [ui]", ui >= 0 && k > ui && k < dev);
        }
        // Drill D: the unified vocabulary + occurrence rule on the flag layer.
        {
            FILE* f = nullptr;
            if (_wfopen_s(&f, wrk.c_str(), L"w") == 0 && f) {
                std::fputs("yes_key=yes\non_key=on\nno_key=no\nempty_key=\ngarbage_key=2\n"
                           "MIXED_case=1\ndup_gav=banana\ndup_gav=1\n", f);
                std::fclose(f);
            }
            expect("=yes -> true", cfg::SelftestFlagTriState(wrk, "yes_key") == 1);
            expect("=on -> true", cfg::SelftestFlagTriState(wrk, "on_key") == 1);
            expect("=no -> false", cfg::SelftestFlagTriState(wrk, "no_key") == -1);
            expect("present-but-empty -> garbage(0)",
                   cfg::SelftestFlagTriState(wrk, "empty_key") == 0);
            expect("=2 -> garbage(0)", cfg::SelftestFlagTriState(wrk, "garbage_key") == 0);
            expect("wrong-case key visible to the flag layer (ci occurrence)",
                   cfg::SelftestFlagTriState(wrk, "mixed_case") == 1);
            const cfg::IniSelftestRead cs = cfg::SelftestReadValue(wrk, "mixed_case");
            expect("wrong-case key visible to the string layer too",
                   cs.found && cs.value == "1");
            expect("garbage-above-valid dup: authoritative line wins -> garbage(0)",
                   cfg::SelftestFlagTriState(wrk, "dup_gav") == 0);
        }
        // Drill H: the reformat settles duplicates and turns the lines not in use into comments --
        // a key's first line stays live, the differing later ones become comments, identical ones
        // are merged, an unknown key and an invalid value become comments (an invalid first line
        // never promotes the second), and a fail-closed row's invalid first line is kept.
        {
            FILE* f = nullptr;
            if (_wfopen_s(&f, wrk.c_str(), L"w") == 0 && f) {
                std::fputs("[net]\nnet.nick=Pelmentor\nnet.ice=disable\nnet.ice=relay\n\n"
                           "[player]\nnameplate=1\nnameplate=0\n\n[dev]\nposinfo=1\n"
                           "static_2nd_player=banana\nstatic_2nd_player=1\ndevkeys=1\ndevkeys=1\n", f);
                std::fclose(f);
            }
            cfg::ReformatStats st;
            expect("tidy reformat returns true", cfg::SelftestReformat(wrk, st));
            expect("tidy retired exactly the three second lines, the unknown and the invalid line",
                   st.retired == 5 && st.collapsed == 1);
            const cfg::IniSelftestRead plate = cfg::SelftestReadValue(wrk, "nameplate");
            expect("a differing duplicate keeps its first line live and the second as a comment",
                   plate.found && plate.value == "1" &&
                   lineIndexOf("nameplate=0") < 0 &&
                   lineIndexOf("; second line, not in use (tidy): nameplate=0") >= 0);
            expect("an invalid first line does not promote the second",
                   lineIndexOf("; second line, not in use (tidy): static_2nd_player=1") >= 0 &&
                   !cfg::SelftestReadValue(wrk, "static_2nd_player").found);
            // A fail-closed row's invalid line is not retired: disabling it would hand the row its
            // default, the value the refusal withholds.
            const cfg::IniSelftestRead ice = cfg::SelftestReadValue(wrk, "net.ice");
            expect("tidy keeps a fail-closed row's invalid first line live, its second a comment",
                   ice.found && ice.value == "disable" &&
                   lineIndexOf("; second line, not in use (tidy): net.ice=relay") >= 0);
            expect("unknown key no longer a live line",
                   !cfg::SelftestReadValue(wrk, "posinfo").found);
            expect("retired lines kept as tagged comments",
                   lineIndexOf("; unknown key (tidy): posinfo=1") >= 0 &&
                   lineIndexOf("; invalid value (tidy): static_2nd_player=banana") >= 0);
            const cfg::IniSelftestRead nick = cfg::SelftestReadValue(wrk, "net.nick");
            const cfg::IniSelftestRead dk = cfg::SelftestReadValue(wrk, "devkeys");
            expect("healthy keys survive the tidy",
                   nick.found && nick.value == "Pelmentor" && dk.found && dk.value == "1");
        }
        // The same with no section header above: a merged copy does not come back with the lines kept at the top.
        {
            FILE* f = nullptr;
            if (_wfopen_s(&f, wrk.c_str(), L"w") == 0 && f) {
                std::fputs("static_2nd_player=banana\nstatic_2nd_player=banana\nnet.nick=x\n", f);
                std::fclose(f);
            }
            cfg::ReformatStats st;
            expect("tidy leaves no live copy of an invalid line written twice above the first section",
                   cfg::SelftestReformat(wrk, st) && st.collapsed == 1 && st.retired == 1 &&
                   !cfg::SelftestReadValue(wrk, "static_2nd_player").found && cfg::SelftestReadValue(wrk, "net.nick").found);
        }
        // A bracketed line of the player's own is kept, a line not in use never stands as a note on the key below it,
        // and a second tidy changes nothing.
        {
            FILE* f = nullptr;
            if (_wfopen_s(&f, wrk.c_str(), L"w") == 0 && f) {
                std::fputs("; my file\n\n[ My Voice Setup ]\nnameplate=1\nnameplate=0\n; why\ndevkeys=1\n", f);
                std::fclose(f);
            }
            cfg::ReformatStats st;
            const bool first = cfg::SelftestReformat(wrk, st);
            const int own = lineIndexOf("[ My Voice Setup ]");
            const int second = lineIndexOf("; second line, not in use (tidy): nameplate=0");
            const int why = lineIndexOf("; why");
            expect("tidy keeps a bracketed line of the player's own", first && own >= 0);
            expect("tidy keeps a note above its key and a line not in use after every key",
                   why >= 0 && lineIndexOf("devkeys=1") == why + 1 && second > lineIndexOf("devkeys=1"));
            const std::string once = fileText();
            cfg::ReformatStats again;
            expect("a second tidy changes nothing",
                   cfg::SelftestReformat(wrk, again) && !once.empty() && fileText() == once && again.retired == 0);
        }
        // An editor's UTF-8 byte-order mark before the first key belongs to the file, not to the
        // key: read as part of it, `net.ice` would be an unknown key and the row would take `all`.
        {
            FILE* f = nullptr;
            if (_wfopen_s(&f, wrk.c_str(), L"wb") == 0 && f) {
                std::fputs("\xEF\xBB\xBFnet.ice=relay\n[dev]\n", f);
                std::fclose(f);
            }
            const cfg::IniSelftestRead bom = cfg::SelftestReadValue(wrk, "net.ice");
            expect("a byte-order mark does not hide the first key",
                   bom.found && bom.value == "relay");
        }
        // Bytes that are not text end the scan as Unreadable; the reader never reads past them.
        // Text mode ended the stream at a Ctrl+Z byte and fgets could not see a zero byte, so a
        // file saved as UTF-16 read as lines holding no key and net.ice fell to its default. A
        // fixture that did not land fails its case rather than reading the previous one.
        auto writeBytes = [&](const std::string& bytes) {
            FILE* f = nullptr;
            if (_wfopen_s(&f, wrk.c_str(), L"wb") != 0 || !f) return false;
            const bool whole = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
            return std::fclose(f) == 0 && whole;
        };
        auto notText = [](const cfg::IniSelftestRead& r) {
            return !r.found && r.scan == 2 && r.fault == cfg::IniFault::NotText;
        };
        {
            // net.ice=relay as Notepad's "Unicode" saves it: UTF-16LE behind its byte-order mark.
            std::string u16 = "\xFF\xFE";
            for (const char c : std::string("net.ice=relay\r\n")) {
                u16 += c;
                u16 += '\0';
            }
            const bool w = writeBytes(u16);
            expect("a UTF-16 ini is unreadable, never absent",
                   w && notText(cfg::SelftestReadValue(wrk, "net.ice")));
        }
        {
            // The mark alone refuses it, where no zero byte comes before the first newline.
            const bool w = writeBytes("\xFF\xFE\nnet.ice=relay\n");
            expect("a UTF-16 byte-order mark alone refuses the file",
                   w && notText(cfg::SelftestReadValue(wrk, "net.ice")));
        }
        {
            const bool w = writeBytes(std::string("devkeys=1\n") + std::string("x=\0\n", 4) +
                                      "net.ice=relay\n");
            expect("a zero byte before the key refuses the file",
                   w && notText(cfg::SelftestReadValue(wrk, "net.ice")));
        }
        {
            // The reader delivers a key read whole before the zero byte, as it does before a
            // mid-stream read error, and still reports the file unreadable...
            const bool w = writeBytes(std::string("net.ice=relay\n") + std::string("x=\0\n", 4));
            const cfg::IniSelftestRead r = cfg::SelftestReadValue(wrk, "net.ice");
            expect("the reader delivers a key read whole before a zero byte",
                   w && r.found && r.value == "relay" && r.scan == 2 &&
                   r.fault == cfg::IniFault::NotText);
            // ...and a fail-closed row refuses it anyway: the part never read may hold a second
            // line of the key, so the file's answer is unknown.
            std::string tok;
            cfg::IniFault why = cfg::IniFault::None;
            expect("a fail-closed row refuses a key read before a zero byte",
                   w && cfg::SelftestResolveFailClosedAt(
                            wrk, coop::config_registry::rows::net_ice, tok, &why) ==
                            cfg::FailClosedRead::Unreadable &&
                       why == cfg::IniFault::NotText);
        }
        {
            const bool w = writeBytes("devkeys=1\n\x1A\nnet.ice=relay\r\n");
            const cfg::IniSelftestRead r = cfg::SelftestReadValue(wrk, "net.ice");
            expect("a Ctrl+Z byte does not end the file",
                   w && r.found && r.value == "relay" && r.scan == 0);
        }
        {
            // Text mode's one translation stays: a CRLF line reaches every consumer, the writer's
            // rebuild included, with an LF ending.
            const bool w = writeBytes("net.ice=relay\r\n[dev]\r\n");
            std::vector<std::string> lines;
            const int scan = cfg::SelftestListLines(wrk, lines);
            expect("a CRLF line is delivered with an LF ending",
                   w && scan == 0 && lines.size() == 2 && lines[0] == "net.ice=relay\n");
        }
        {
            // The reader fills 4096 bytes at a time: a CRLF split across two reads still arrives
            // as LF, and a line longer than a read arrives whole.
            const std::string edge = "k=" + std::string(4093, 'a');  // its CR is byte 4095
            const std::string big = "big=" + std::string(10000, 'b');
            const bool w = writeBytes(edge + "\r\n" + big + "\n" + "net.ice=relay\n");
            std::vector<std::string> lines;
            const int scan = cfg::SelftestListLines(wrk, lines);
            expect("a CRLF split across two reads arrives as LF, a long line whole",
                   w && scan == 0 && lines.size() == 3 && lines[0] == edge + "\n" &&
                       lines[1] == big + "\n" && lines[2] == "net.ice=relay\n");
        }
        {
            // A Ctrl+Z inside a value is part of it now, as the file holds it: the fail-closed row
            // refuses the value rather than read the token text mode cut it to.
            const bool w = writeBytes("net.ice=relay\x1A");
            std::string tok;
            expect("a Ctrl+Z inside a value refuses the fail-closed row",
                   w && cfg::SelftestResolveFailClosedAt(
                            wrk, coop::config_registry::rows::net_ice, tok, nullptr) ==
                            cfg::FailClosedRead::Refused);
        }
        {
            const bool w = writeBytes("[net]\r\nnet.ice=relay\r\n");
            std::string tok;
            expect("a readable relay line resolves to relay",
                   w && cfg::SelftestResolveFailClosedAt(
                            wrk, coop::config_registry::rows::net_ice, tok, nullptr) ==
                            cfg::FailClosedRead::Value &&
                       tok == "relay");
        }
        ::DeleteFileW(wrk.c_str());
    }

    // ---- arc-3 C5 typed-resolver drills: absent path -> row DEFAULT, the
    // net.role sentinel triple, range-garbage -> default, and the env-layer
    // control on the live resolver (design class 5).
    if (!dir.empty()) {
        const std::wstring absent = dir + L"\\__no_such_typed__.ini";
        const std::wstring wrk = dir + L"\\__typed_drill__.ini";
        namespace reg = coop::config_registry;
        auto expect = [&](const char* what, bool ok) {
            ++cases;
            if (ok) UE_LOGI("config-selftest: arc3 %s ok", what);
            else { UE_LOGW("config-selftest: arc3 FAIL %s", what); ++fail; }
        };
        // Absent path: every kind falls to ITS ROW's default (these reads have
        // no env layer).
        expect("flag absent -> def false [devkeys]",
               cfg::SelftestResolveFlagAt(absent, reg::rows::devkeys) == false);
        expect("flag absent -> def true [enabled = MasterEnabled twin]",
               cfg::SelftestResolveFlagAt(absent, reg::rows::enabled) == true);
        expect("int absent -> def 1000 [desk_diag_ms]",
               cfg::SelftestResolveIntAt(absent, reg::rows::desk_diag_ms) == 1000);
        {
            const float v = cfg::SelftestResolveFloatAt(absent, reg::rows::ui_chat_size);
            expect("float absent -> def 1.0 [ui.chat.size]", v > 0.9999f && v < 1.0001f);
        }
        expect("enum absent -> def everyone [world.sleep_speedup]",
               cfg::SelftestResolveEnumAt(absent, reg::rows::world_sleep_speedup) == "everyone");
        expect("string absent -> def G [voice.ptt_key]",
               cfg::SelftestResolveStringAt(absent, reg::rows::voice_ptt_key) == "G");
        // The net.role empty-sentinel TRIPLE: absent SILENT / present-but-empty
        // LOUD / garbage LOUD -- all resolve to the "" unset sentinel in
        // memory; LOUD = the value fails the sweep's own ValueValidForKey
        // (raw fopen: the T3b writer would rightly REFUSE these values).
        expect("net.role absent -> \"\" (silent)",
               cfg::SelftestResolveEnumAt(absent, reg::rows::net_role).empty());
        {
            FILE* f = nullptr;
            if (_wfopen_s(&f, wrk.c_str(), L"w") == 0 && f) {
                std::fputs("net.role=\n", f);
                std::fclose(f);
            }
            expect("net.role present-empty -> \"\" in memory",
                   cfg::SelftestResolveEnumAt(wrk, reg::rows::net_role).empty());
            expect("net.role present-empty is LOUD (sweep-invalid)",
                   !cfg::ValueValidForKey("net.role", "", nullptr));
            if (_wfopen_s(&f, wrk.c_str(), L"w") == 0 && f) {
                std::fputs("net.role=banana\n", f);
                std::fclose(f);
            }
            expect("net.role garbage -> \"\" in memory",
                   cfg::SelftestResolveEnumAt(wrk, reg::rows::net_role).empty());
            expect("net.role garbage is LOUD (sweep-invalid)",
                   !cfg::ValueValidForKey("net.role", "banana", nullptr));
            if (_wfopen_s(&f, wrk.c_str(), L"w") == 0 && f) {
                std::fputs("net.role=HOST\n", f);
                std::fclose(f);
            }
            expect("net.role valid ci token -> canonical 'host' (silent)",
                   cfg::SelftestResolveEnumAt(wrk, reg::rows::net_role) == "host" &&
                       cfg::ValueValidForKey("net.role", "HOST", nullptr));
            // Range-garbage on a numeric row -> the row default, not a clamp.
            if (_wfopen_s(&f, wrk.c_str(), L"w") == 0 && f) {
                std::fputs("desk_diag_ms=99999999\n", f);
                std::fclose(f);
            }
            expect("int out-of-range -> def 1000 [desk_diag_ms]",
                   cfg::SelftestResolveIntAt(wrk, reg::rows::desk_diag_ms) == 1000);
            ::DeleteFileW(wrk.c_str());
        }
        // ENV layer control on the LIVE resolver, dedicated env-twinned row
        // (voice.loopback def=false; voice booted long before this thread, so
        // the brief window cannot re-latch anything). Set -> wins over def;
        // garbage env -> the default applies (garbage never truthy); restored
        // to the exact prior state after.
        {
            char old[256] = {};
            const DWORD oldLen =
                ::GetEnvironmentVariableA("VOTVCOOP_VOICE_LOOPBACK", old, sizeof(old));
            ::SetEnvironmentVariableA("VOTVCOOP_VOICE_LOOPBACK", "1");
            expect("env set -> wins over def [voice.loopback]",
                   cfg::ResolveFlag(reg::rows::voice_loopback) == true);
            ::SetEnvironmentVariableA("VOTVCOOP_VOICE_LOOPBACK", "banana");
            expect("env garbage -> row def false [voice.loopback]",
                   cfg::ResolveFlag(reg::rows::voice_loopback) == false);
            ::SetEnvironmentVariableA("VOTVCOOP_VOICE_LOOPBACK",
                                      (oldLen > 0 && oldLen < sizeof(old)) ? old : nullptr);
        }
    }

    // ---- catalog drills: the boot-generated multivoid.ini.example through the
    // six detectors and the round-trip, then seven doctored-copy negative
    // controls, so each detector must PROVE it can fire, plus the locale canary.
    if (!dir.empty()) {
        namespace reg = coop::config_registry;
        auto expect = [&](const char* what, bool ok) {
            ++cases;
            if (ok) UE_LOGI("config-selftest: arc4 %s ok", what);
            else { UE_LOGW("config-selftest: arc4 FAIL %s", what); ++fail; }
        };
        {
            // FIRST assert: this BOOT's generation outcome (stale-green channel --
            // surviving old bytes must not pass a failed writer).
            int keys = 0;
            const cfg::ExampleGen gs = cfg::ExampleGenStatus(&keys);
            expect("catalog generated/up-to-date this boot",
                   gs == cfg::ExampleGen::Regenerated || gs == cfg::ExampleGen::UpToDate);
            expect("catalog key count sane (>= 100)", keys >= 100);
            const std::wstring live =
                coop::data_home::Of(coop::data_home::kIniUnit).folder + L"\\multivoid.ini.example";
            const std::wstring scratch = dir + L"\\__catalog_rt__.ini";
            // The real gate: the LIVE boot-generated bytes verify green.
            expect("catalog verify green on the live boot-generated file",
                   cfg::SelftestExampleVerify(live, scratch) == 0);
            // Doctored-copy negative controls. Each mutation targets ONE detector;
            // the verifier must return > 0 on every one of them.
            std::vector<std::string> lines;
            cfg::SelftestListLines(live, lines);
            const std::wstring doc = dir + L"\\__catalog_doc__.ini";
            auto runDoctored = [&](const char* what,
                                   const std::vector<std::string>& doctored) {
                FILE* f = nullptr;
                if (_wfopen_s(&f, doc.c_str(), L"wb") != 0 || !f) {
                    UE_LOGW("config-selftest: arc4 FAIL %s (cannot write doctored copy)", what);
                    ++fail;
                    return;
                }
                for (const auto& l : doctored) std::fwrite(l.data(), 1, l.size(), f);
                std::fclose(f);
                expect(what, cfg::SelftestExampleVerify(doc, scratch, /*control=*/true) > 0);
            };
            auto findLine = [&](const char* prefix) -> int {
                for (size_t i = 0; i < lines.size(); ++i)
                    if (lines[i].rfind(prefix, 0) == 0) return static_cast<int>(i);
                return -1;
            };
            const int devkeysIdx = findLine("; devkeys=");
            const int sizeIdx = findLine("; ui.chat.size=");
            const int modeIdx = findLine("; voice.mode=");
            const int netHdrIdx = findLine("[net]");
            expect("control anchors located",
                   devkeysIdx >= 0 && sizeIdx >= 0 && modeIdx >= 0 && netHdrIdx >= 0);
            if (devkeysIdx >= 0 && sizeIdx >= 0 && modeIdx >= 0 && netHdrIdx >= 0) {
                {  // c1a flag flip -> round-trip comparator
                    auto d = lines;
                    d[devkeysIdx] = "; devkeys=1\n";
                    runDoctored("control flag-flip fires", d);
                }
                {  // c1b float nudge -> round-trip comparator
                    auto d = lines;
                    d[sizeIdx] = "; ui.chat.size=1.01\n";
                    runDoctored("control float-nudge fires", d);
                }
                {  // c1c enum OTHER-valid-token -> round-trip comparator
                    auto d = lines;
                    d[modeIdx] = "; voice.mode=activation\n";
                    runDoctored("control enum-other-token fires", d);
                }
                {  // c2 over-long line -> wrap detector
                    auto d = lines;
                    d.push_back(";; " + std::string(115, 'x') + "\n");
                    runDoctored("control over-long-line fires", d);
                }
                {  // c3a duplicated key -> exactly-once
                    auto d = lines;
                    d.push_back(lines[static_cast<size_t>(devkeysIdx)]);
                    runDoctored("control dup-key fires", d);
                }
                {  // c3b deleted key (ZERO direction) -> presence scan + FOUND
                    auto d = lines;
                    d.erase(d.begin() + devkeysIdx);
                    runDoctored("control deleted-key fires", d);
                }
                {  // c4 env var in copyable form -> env-only pattern
                    auto d = lines;
                    d.push_back("; VOTVCOOP_SCENARIO=play\n");
                    runDoctored("control env-copyable fires", d);
                }
                {  // c5 single-; prose -> not-key=value / orphan branches
                    auto d = lines;
                    d.push_back("; just some prose accidentally single-commented\n");
                    d.push_back("; bogus.key=1\n");
                    runDoctored("control orphan/prose-single fires", d);
                }
                {  // c6 wrong section -> section-placement detector
                    auto d = lines;
                    const std::string moved = d[static_cast<size_t>(devkeysIdx)];
                    d.erase(d.begin() + devkeysIdx);
                    d.insert(d.begin() + netHdrIdx + 1, moved);
                    runDoctored("control wrong-section fires", d);
                }
                ::DeleteFileW(doc.c_str());
            }
        }
        // The keys of retired rows: no row, and a note for the sweep.
        expect("ui.scale is retired: unknown, with a note",
               !reg::IsKnownKey("ui.scale") && reg::RetiredKeyNote("ui.scale") != nullptr);
        expect("ui.font.menu is retired: unknown, with a note",
               !reg::IsKnownKey("ui.font.menu") && reg::RetiredKeyNote("ui.font.menu") != nullptr);
        expect("ragdoll_bone_overlay is retired: unknown, with a note",
               !reg::IsKnownKey("ragdoll_bone_overlay") && reg::RetiredKeyNote("ragdoll_bone_overlay") != nullptr);
        expect("dev_menu_key is retired: unknown, with a note",
               !reg::IsKnownKey("dev_menu_key") && reg::RetiredKeyNote("dev_menu_key") != nullptr);
        // Locale canary (R8): a NON-default float value through the PRODUCT
        // parse path -- a comma-locale flip turns this into parse-fail ->
        // default (1.0), which the assert catches loudly.
        {
            const std::wstring wrk = dir + L"\\__locale_canary__.ini";
            FILE* f = nullptr;
            if (_wfopen_s(&f, wrk.c_str(), L"w") == 0 && f) {
                std::fputs("ui.chat.size=1.5\n", f);
                std::fclose(f);
            }
            const float v = cfg::SelftestResolveFloatAt(wrk, reg::rows::ui_chat_size);
            expect("locale canary: product float parse reads 1.5", v > 1.4999f && v < 1.5001f);
            ::DeleteFileW(wrk.c_str());
        }
    }

    // Fault injection (design T4 must-FAIL control): a mid-stream error must
    // yield Unreadable(2) -- with lines already delivered and with none.
    for (const int n : {2, 0}) {
        ++cases;
        const int st = cfg::SelftestScanWithFailure(n);
        if (st != 2) {
            UE_LOGW("config-selftest: FAIL fault-injection(after=%d) -> scan=%d (want 2)", n, st);
            ++fail;
        } else {
            UE_LOGI("config-selftest: fault-injection(after=%d) -> Unreadable ok", n);
        }
    }
    // The runtime layer: SetValue's own code on a scratch ini. The game thread's queue is FIFO, so
    // a task that ran means every notification posted before it ran.
    const auto add = [&](const cfg::SelftestTally& t) {
        fail += t.fail;
        cases += t.cases;
    };
    add(cfg::SelftestRuntimeLayer(
        [] { ue_wrap::game_thread::RunAndWait([](std::atomic<int>& a) { a.store(1); }); },
        [] { return ue_wrap::game_thread::IsGameThread(); }));
    add(cfg::SelftestQuotedValues());
    add(cfg::SelftestFailClosedSession());
    add(cfg::SelftestAnnounce());
    add(cfg::SelftestSettingWords());
    UE_LOGI("config-selftest: DONE fail=%d cases=%d", fail, cases);
}

DWORD WINAPI ConfigSelftestThread(LPVOID) {
    RunConfigSelftest();
    return 0;
}

}  // namespace harness::autotest
