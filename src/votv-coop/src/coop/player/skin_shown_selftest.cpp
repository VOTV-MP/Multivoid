// coop/player/skin_shown_selftest.cpp -- the boot selftest of what is shown: the name on a body for every record and
// verdict, and the bound on the pak names asked for one occupant of a slot.

#include "coop/player/skin_shown.h"

#include "ue_wrap/core/log.h"

#include <mutex>
#include <string>

namespace coop::skin_shown {

bool RunSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        int total = 0, pass = 0;
        std::string firstFail;
        const auto expect = [&](bool ok, const std::string& what) {
            ++total;
            if (ok) ++pass;
            else if (firstFail.empty()) firstFail = what;
        };
        const auto shows = [&](const coop::net::SkinRecord& record, Verdict seen, const char* name, bool notHere,
                               const std::string& what, bool backupHere = true) {
            const Shown s = ShownOf(record, seen, backupHere);
            expect(s.name == name && s.notHere == notHere, what);
        };
        const coop::net::SkinRecord nothing{};
        const coop::net::SkinRecord shipped{6, 0, ""};
        const coop::net::SkinRecord pak{6, 1, "hl_einstein_v1sc"};
        const coop::net::SkinRecord unknown{255, 0, ""};
        for (const Verdict v : {Verdict::None, Verdict::Yes, Verdict::No}) {
            const std::string n = std::to_string(static_cast<int>(v));
            shows(nothing, v, "", false, "nothing said, verdict " + n);
            shows(shipped, v, "kerfur_maid", false, "a shipped skin, verdict " + n);
            shows(unknown, v, "dr_kel", false, "a number this build does not know, verdict " + n);
        }
        shows(pak, Verdict::None, "kerfur_maid", false, "a pak not asked yet shows the backup");
        shows(pak, Verdict::Yes, "hl_einstein_v1sc", false, "a pak found here shows");
        shows(pak, Verdict::No, "kerfur_maid", true, "a pak not here shows the backup");
        shows(pak, Verdict::No, "dr_kel", true, "a backup that is not here either gives the stock body", false);
        shows(shipped, Verdict::None, "dr_kel", false, "a shipped skin that is not here gives the stock body", false);
        const coop::net::SkinRecord served{6, 2, std::string(32, '\x07')}, own{6, 3, ""};
        const char* const body = "host-0707070707070707070707070707070707070707";
        shows(served, Verdict::None, "kerfur_maid", false, "a server's skin not there yet shows the backup");
        shows(served, Verdict::Yes, body, false, "a server's skin that is made shows");
        shows(served, Verdict::No, "kerfur_maid", true, "a server's skin that cannot be had shows the backup");
        for (const Verdict v : {Verdict::None, Verdict::Yes, Verdict::No})
            shows(own, v, "kerfur_maid", false, "a file of their own shows the backup, verdict " +
                                                    std::to_string(static_cast<int>(v)));

        AskedNames first;
        bool room = true;
        for (size_t i = 0; i < kAskedNamesMax; ++i) room = room && first.Admit("pak_" + std::to_string(i));
        expect(room, "the bound admits its own count of names");
        expect(!first.Admit("one_more"), "a name past the bound is not asked");
        expect(first.Admit("pak_0"), "a name asked before stays asked");

        verdict = firstFail.empty();
        if (verdict) UE_LOGI("skin_shown selftest: %d/%d PASS", pass, total);
        else UE_LOGE("skin_shown selftest FAIL: %s (%d of %d passed)", firstFail.c_str(), pass, total);
    });
    return verdict;
}

}  // namespace coop::skin_shown
