// coop/props/prop_record_claims_selftest.cpp -- the boot selftest of the keep's rule; see coop/props/prop_record_claims.h.

#include "coop/props/prop_record_claims.h"
#include "prop_record_claims_table.h"

#include "ue_wrap/core/log.h"

namespace coop::prop_record_claims {

namespace {

namespace SR = ue_wrap::save_record;

// The shape of an owned class: a camera's [active, isLight] at bools[1][0..1] and a kerfus's energy at floats[1][0].
const SR::RecordField kBoolsField{SR::RecordGroup::Bools, 1, 0, 2};
const SR::RecordField kFloatField{SR::RecordGroup::Floats, 1, 0, 1};

// The receiver's own record: base bools[0], the leaf's [1, 0] at bools[1]; base floats[0], the leaf's 42 at floats[1].
SR::SaveRecord OwnRecord() {
    SR::SaveRecord r;
    r.bools  = {{1, 0, 0, 0}, {1, 0}};
    r.floats = {{5.f}, {42.f}};
    return r;
}

}  // namespace

bool RunKeepSelftest() {
    int pass = 0, total = 0;
    auto ok = [&](bool cond, const char* what) {
        ++total;
        if (cond) ++pass;
        else UE_LOGE("prop_record_claims selftest: FAIL -- %s", what);
    };
    const SR::SaveRecord own = OwnRecord();
    const std::vector<SR::RecordField> fields{kBoolsField, kFloatField};
    uint32_t replaced = 0;

    // A forged value: every owned element reads the receiver's, an element beside them stands as sent.
    SR::SaveRecord forged;
    forged.bools  = {{1, 0, 0, 0}, {0, 1, 1}};
    forged.floats = {{5.f}, {777.f, 9.f}};
    ok(SR::KeepFields(forged, own, fields, &replaced), "a forged record was refused");
    ok(forged.bools[1][0] == 1 && forged.bools[1][1] == 0, "a forged bool outlived the keep");
    ok(forged.floats[1][0] == 42.f, "a forged float outlived the keep");
    ok(forged.bools[1][2] == 1 && forged.floats[1][1] == 9.f, "an element past the address was changed");
    ok(replaced == 3, "the replaced count was not the three forged elements");

    // A well-formed record with empty groups: the groups grow to the address and hold the receiver's values.
    SR::SaveRecord empty;
    ok(SR::KeepFields(empty, own, fields, nullptr), "an empty record was refused");
    ok(empty.bools.size() == 2 && empty.bools[1].size() == 2, "an empty bools group did not grow to the address");
    ok(empty.bools[1][0] == 1 && empty.bools[1][1] == 0, "an empty bools group did not take the receiver's values");
    ok(empty.floats.size() == 2 && empty.floats[1].size() == 1 && empty.floats[1][0] == 42.f,
       "an empty floats group did not take the receiver's value");

    // A group longer than the address: the owned elements are the receiver's, the rest is the sender's.
    SR::SaveRecord longer;
    longer.bools  = {{0, 0, 0, 0}, {0, 1, 1, 1, 1}, {1}};
    longer.floats = {{1.f}, {1.f, 2.f, 3.f}};
    ok(SR::KeepFields(longer, own, fields, nullptr), "a longer record was refused");
    ok(longer.bools[1][0] == 1 && longer.bools[1][1] == 0 && longer.bools[1].size() == 5, "a longer bools group was cut or kept");
    ok(longer.floats[1][0] == 42.f && longer.floats[1].size() == 3, "a longer floats group was cut or kept");

    // A receiver that lacks an address keeps nothing and says so: the record is left as it came.
    SR::SaveRecord short_own;
    short_own.bools  = {{1, 0, 0, 0}, {1}};
    short_own.floats = {{5.f}, {42.f}};
    SR::SaveRecord untouched;
    untouched.bools  = {{0}, {0, 1}};
    untouched.floats = {{1.f}, {777.f}};
    ok(!SR::KeepFields(untouched, short_own, fields, nullptr), "a receiver short of an address kept");
    ok(untouched.bools[1][0] == 0 && untouched.floats[1][0] == 777.f, "a refused keep wrote into the record");

    // The claims table, on a table of its own: a malformed declaration holds nothing, the scopes resolve apart, and a whole-class
    // claim leaves no field.
    {
        const SR::RecordField bad{static_cast<SR::RecordGroup>(99), 1, 0, 1};
        const SR::RecordField empty_count{SR::RecordGroup::Bools, 1, 0, 0};
        const SR::RecordField host_only{SR::RecordGroup::Bools, 1, 0, 1};
        const SR::RecordField every_peer{SR::RecordGroup::Bools, 1, 1, 1};
        const auto covers = [](const std::wstring& name) { return name == L"K"; };
        table::Claims claims;
        ok(table::AddFields(claims, L"K", {bad}, KeepScope::HostOnly) == table::Added::Refused, "a group past the ten was taken");
        ok(table::AddFields(claims, L"K", {host_only, empty_count}, KeepScope::EveryPeer) == table::Added::Refused,
           "an empty count was taken");
        ok(claims.empty(), "a refused declaration left a claim, the good field beside the bad one included");

        ok(table::AddFields(claims, L"K", {host_only}, KeepScope::HostOnly) == table::Added::Changed, "a host-only field was refused");
        ok(table::AddFields(claims, L"K", {host_only}, KeepScope::HostOnly) == table::Added::Already, "a repeat declaration changed the table");
        table::Resolved r = table::Resolve(claims, covers);
        ok(r.fields.size() == 1 && r.everyPeer.empty(), "a host-only field resolved as every-peer");

        ok(table::AddFields(claims, L"K", {every_peer}, KeepScope::EveryPeer) == table::Added::Changed, "an every-peer field was refused");
        r = table::Resolve(claims, covers);
        ok(r.fields.size() == 2 && r.everyPeer.size() == 1 && r.everyPeer[0].first == 1, "both scopes did not resolve, or the client set held a host-only field");
        ok(table::Resolve(claims, [](const std::wstring&) { return false; }).fields.empty(), "a class no claim covers resolved fields");

        // The awaited-record judge: new once, resolved with the class, never beside a whole-class claim.
        const AcceptFn judge = [](void*, uint8_t, const SR::SaveRecord&) { return false; };
        ok(table::AddFields(claims, L"K", {every_peer}, KeepScope::EveryPeer, judge) == table::Added::Changed, "a judge was not new");
        ok(table::AddFields(claims, L"K", {every_peer}, KeepScope::EveryPeer, judge) == table::Added::Already, "a repeat judge changed the table");
        ok(table::Resolve(claims, covers).accept == judge, "a class's judge did not resolve");
        ok(table::Resolve(claims, [](const std::wstring&) { return false; }).accept == nullptr, "a judge resolved for a class no claim covers");

        ok(table::AddWhole(claims, L"K") && !table::AddWhole(claims, L"K"), "a whole-class claim was not new once");
        r = table::Resolve(claims, covers);
        ok(r.whole && r.fields.empty() && r.everyPeer.empty() && !r.accept, "a whole-class claim left fields or a judge");
    }

    if (pass == total) UE_LOGI("prop_record_claims selftest: %d of %d passed", pass, total);
    return pass == total;
}

}  // namespace coop::prop_record_claims
