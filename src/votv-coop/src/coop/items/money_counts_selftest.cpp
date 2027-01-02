// coop/items/money_counts_selftest.cpp -- the money count's table on stated tables of its own: in, out, the reserved unit's
// every exit, what a record carries, the floor, the cap on names and the count's text both ways.

#include "coop/items/money_counts.h"

#include "money_counts_table.h"

#include "ue_wrap/core/log.h"

#include <string>
#include <vector>

namespace coop::money_counts {
namespace {

using detail::Book;
using detail::Purse;
using ue_wrap::save_record::SaveRecord;

int g_checks = 0;
int g_fails = 0;

void Check(bool ok, const char* what) {
    ++g_checks;
    if (ok) return;
    ++g_fails;
    UE_LOGE("money_counts[selftest]: FAIL: %s", what);
}

const std::wstring kOne = L"pmoney_c_1";
const std::wstring kFive = L"pmoney_c_5";

SaveRecord Named(const wchar_t* name) {
    SaveRecord r;
    r.names = {{name}};
    return r;
}

void Names() {
    Check(detail::MoneyKey(kOne) == kOne && detail::MoneyKey(L"PMoney_C_1") == kOne, "a money name in another case");
    Check(detail::MoneyKey(L"pmoney_").empty() && detail::MoneyKey(L"money_c_1").empty() && detail::MoneyKey(L"None").empty(),
          "a name that is no money item's was taken");
    Check(detail::MoneyKey(L"pmoney_c,1").empty() && detail::MoneyKey(L"pmoney_c:1").empty(), "a name the text cannot hold");
}

void InAndOut() {
    Purse p;
    Check(p.Count(kOne) == 0 && !p.Spend(kOne), "an empty count spends");
    Check(p.Add(kOne) && p.Add(kOne) && p.Add(kFive) && p.Count(kOne) == 2 && p.Count(kFive) == 1,
          "two of one name, one of another");
    Check(p.Spend(kOne) && p.Count(kOne) == 1, "one unit off");
    Check(p.Spend(kOne) && p.Count(kOne) == 0, "the last unit off");
    Check(!p.Spend(kOne) && p.Count(kOne) == 0, "the count went below zero");
    Check(p.Count(kFive) == 1, "another name's count moved");
}

void Reserved() {
    Purse p;
    p.Add(kOne);
    Check(!p.Reserve(kFive, 1, false), "a name not counted was reserved");
    Check(p.Reserve(kOne, 1, false) && p.Free(kOne) == 0 && p.Count(kOne) == 1, "the reserved unit is held, not free");
    Check(!p.Spend(kOne) && !p.Reserve(kOne, 1, false), "the reserved unit went a second way");
    Check(p.Text() == "pmoney_c_1:1", "the text writes the reserved unit as held");
    Check(p.ReturnReserved() && p.Free(kOne) == 1 && !p.ReturnReserved(), "the reserved unit given back once");
    Check(p.Reserve(kOne, 1, false) && p.PayReserved() && p.Count(kOne) == 0 && !p.PayReserved(), "the reserved unit paid once");
    Check(p.Reserve(kOne, 1, true) && p.PayReserved() && p.Count(kOne) == 0, "a reservation on nothing paid below zero");

    // The exits of a leave, a session's end and a world's change, on a book.
    Book b;
    b.Of("a").Add(kOne);
    b.Of("b").Add(kOne);
    b.Of("a").Reserve(kOne, 1, false);
    b.Of("b").Reserve(kOne, 2, false);
    Check(b.ReturnSlot(1) == 1 && b.Of("a").Free(kOne) == 1 && b.Of("b").Free(kOne) == 0, "a leave gives back its own");
    Check(b.ReturnAll() == 1 && b.Of("b").Free(kOne) == 1 && b.Of("b").Count(kOne) == 1, "a session's end gives back all");
    b.Of("a").Reserve(kOne, 1, false);
    b.Clear();
    Check(b.Size() == 0 && !b.Find("a"), "another world kept a count");
}

void Carried() {
    SaveRecord box = Named(L"box");
    SaveRecord inner = Named(L"box");
    inner.nested = {Named(L"pmoney_c_5"), Named(L"mre")};
    box.nested = {Named(L"pmoney_c_1"), inner};
    std::vector<std::wstring> names;
    detail::MoneyNamesOf(box, names);
    Check(names.size() == 2 && names[0] == kOne && names[1] == kFive, "the money a record carries, nested too");
    names.clear();
    detail::MoneyNamesOf(Named(L"pmoney_c_1"), names);
    Check(names.size() == 1 && names[0] == kOne, "a money record of its own");
    names.clear();
    detail::MoneyNamesOf(SaveRecord{}, names);
    Check(names.empty(), "a record with no name");
}

// A dropped container's contents against the count: the earlier records are kept up to the free units, the rest taken out.
void PastTheCount() {
    Purse p;
    p.Add(kOne);
    p.Add(kOne);
    p.Reserve(kOne, 1, false);
    SaveRecord inner = Named(L"box");
    inner.nested = {Named(L"pmoney_c_1"), Named(L"mre")};
    std::vector<SaveRecord> recs{Named(L"pmoney_c_1"), Named(L"pmoney_c_5"), inner};
    std::vector<std::wstring> taken;
    detail::TakeOutPast(p, recs, taken);
    Check(recs.size() == 2 && recs[0].names[0][0] == kOne && recs[1].nested.size() == 1 && recs[1].nested[0].names[0][0] == L"mre",
          "what is kept of a container's records");
    Check(taken.size() == 2 && taken[0] == kFive && taken[1] == kOne && p.Count(kOne) == 2, "what is taken out, nothing spent");
}

void Capped() {
    Purse p;
    bool all = true;
    for (size_t i = 0; i < detail::kMaxNames; ++i) all = p.Add(L"pmoney_c_" + std::to_wstring(i)) && all;
    Check(all, "a name under the cap was refused");
    Check(!p.Add(L"pmoney_c_999"), "a name past the cap was taken");
    Check(p.Add(L"pmoney_c_0") && p.Count(L"pmoney_c_0") == 2, "a held name stopped counting at the cap");
}

void Text() {
    Purse p;
    Check(p.Text().empty(), "an empty count's text");
    p.Add(kFive);
    p.Add(kOne);
    p.Add(kOne);
    const std::string text = p.Text();
    Check(text == "pmoney_c_1:2,pmoney_c_5:1", "the text of a count");
    Purse back;
    Check(back.SetText(text) && back.Count(kOne) == 2 && back.Count(kFive) == 1 && back.Text() == text, "the text read back");
    Check(back.SetText("") && back.Count(kOne) == 0 && back.Text().empty(), "an empty text is an empty count");
    for (const char* bad : {"pmoney_c_1", "pmoney_c_1:", "pmoney_c_1:0", "pmoney_c_1:x", "pmoney_c_1:1,", "nope:1",
                            "pmoney_c_1:1,pmoney_c_1:1", ":1", "pmoney_c_1:99999999"}) {
        back.SetText(text);
        Check(!back.SetText(bad) && back.Text().empty(), bad);
    }
}

void Lines() {
    Purse p;
    Check(p.Lines() == "none", "no change yet");
    for (int i = 0; i < 7; ++i) p.Note(std::to_string(i));
    Check(p.Lines() == "2; 3; 4; 5; 6", "the last five changes");
}

}  // namespace

void RunSelftest() {
    static bool s_done = false;
    if (s_done) return;
    s_done = true;
    Names();
    InAndOut();
    Reserved();
    Carried();
    PastTheCount();
    Capped();
    Text();
    Lines();
    if (g_fails == 0)
        UE_LOGI("money_counts[selftest]: ALL PASS (%d checks)", g_checks);
    else
        UE_LOGE("money_counts[selftest]: %d of %d checks FAILED", g_fails, g_checks);
}

}  // namespace coop::money_counts
