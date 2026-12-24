// coop/printer_model/model_selftest_rows.cpp -- the selftest's rows of what crosses: the receive boundary, the host's and
// the guest's tables, and the work area's rules on a scratch folder under the mod data, removed after.

#include "model_selftest_detail.h"

#include "coop/printer_model/model_file.h"
#include "coop/printer_model/model_rows.h"
#include "coop/printer_model/model_tree.h"
#include "ue_wrap/core/paths.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

namespace coop::printer_model::selftest {
namespace {

namespace fs = std::filesystem;
using Due = GuestRows::Due;

Id IdOf(uint32_t n) {
    Id id{};
    std::memcpy(id.data(), &n, sizeof(n));
    return id;
}

void BoundaryRows(Checker& check) {
    coop::net::PrinterModelRowPayload sent{}, out{};
    sent.hash = 7;
    sent.bytes = 100;
    const size_t n = sizeof(sent);
    check(AcceptRow(true, 0, &sent, n, out) && out.hash == 7 && out.bytes == 100, "a row from the host is taken");
    check(!AcceptRow(false, 0, &sent, n, out), "a row arriving at a host is refused");
    check(!AcceptRow(true, 2, &sent, n, out), "a row from another guest is refused");
    check(!AcceptRow(true, 0, &sent, n - 1, out) && !AcceptRow(true, 0, &sent, n + 1, out), "a row of another size is refused");
    sent.bytes = 0;
    check(!AcceptRow(true, 0, &sent, n, out), "a row of no bytes is refused");
    sent.bytes = kFileMaxBytes + 1;
    check(!AcceptRow(true, 0, &sent, n, out), "a row past the model file's bound is refused");
    sent.bytes = kFileMaxBytes;
    check(AcceptRow(true, 0, &sent, n, out), "a row at the bound is taken");
    sent.hash = 0;
    check(!AcceptRow(true, 0, &sent, n, out), "a row of no hash is refused");
}

bool ServingFirst(const Id& id) { return id == IdOf(1); }

void HostRowsRows(Checker& check) {
    const auto row = [](uint32_t n, uint32_t bytes) {
        HostRow r;
        r.hash = n;
        r.id = IdOf(n);
        r.bytes = bytes;
        return r;
    };
    HostRows rows;
    std::vector<HostRow> out;
    for (uint32_t i = 1; i <= kRowsMax; ++i) rows.Add(row(i, 1), nullptr, out);
    check(out.empty() && rows.All().size() == kRowsMax, "the host keeps its bound of rows");
    rows.Add(row(100, 1), nullptr, out);
    check(out.size() == 1 && out[0].hash == 1 && !rows.ByHash(1) && rows.ByHash(100), "past it the oldest goes");
    rows.Clear();
    out.clear();
    for (uint32_t i = 1; i <= kRowsMax + 1; ++i) rows.Add(row(i, 1), &ServingFirst, out);
    check(out.size() == 1 && out[0].hash == 2 && rows.ByHash(1), "a file on its way is kept, the next oldest goes");
    rows.Clear();
    out.clear();
    const uint32_t third = static_cast<uint32_t>(kRowsMaxBytes / 3) + 1;
    for (uint32_t i = 1; i <= 3; ++i) rows.Add(row(i, third), nullptr, out);
    check(out.size() == 1 && out[0].hash == 1, "the bytes are bounded too");
    out.clear();
    rows.Add(row(3, third), nullptr, out);
    check(out.empty() && rows.All().size() == 2 && rows.ById(IdOf(3)), "a row told again replaces itself");
}

void GuestRowsRows(Checker& check) {
    {
        GuestRows t;
        Due a, b;
        check(t.Add(1, IdOf(1), 10, a) && a.announce.empty(), "a row nothing names waits for the end of the list");
        t.ListEnd(b);
        check(b.listEnd && b.announce.size() == 1 && b.announce[0].id == IdOf(1), "at the end it is offered");
        Due c;
        t.Add(2, IdOf(2), 10, c);
        check(c.announce.size() == 1, "a row after the end is offered at once");
        Due d, e;
        check(t.Named(2, L"a", d) && d.withdraw.empty(), "naming an offered row starts a check and keeps it offered");
        t.Checked(2, L"a", true, e);
        check(e.withdraw.size() == 1 && e.withdraw[0] == IdOf(2), "an own folder that matches withdraws it");
    }
    {
        GuestRows t;
        Due a, b, c, d;
        t.Add(1, IdOf(1), 10, a);
        t.Named(1, L"a", b);
        t.ListEnd(c);
        check(!c.listEnd && c.announce.empty(), "the end of the list is held while a folder is checked");
        t.Checked(1, L"a", false, d);
        check(d.listEnd && d.announce.size() == 1, "the last check offers the row and lets the end pass");
        Due e;
        check(!t.Named(1, L"a", e), "a name is checked once");
    }
    {
        GuestRows t;
        Due a, b, c, d;
        t.Named(1, L"a", a);
        t.Add(1, IdOf(1), 10, b);
        t.Checked(1, L"a", true, c);
        t.ListEnd(d);
        check(b.announce.empty() && c.announce.empty() && d.announce.empty() && d.listEnd, "an own model is never offered");
        Due e, f;
        t.Named(1, L"b", e);
        t.Checked(1, L"b", false, f);
        check(f.announce.size() == 1, "a second name that does not match offers it");
    }
    {
        GuestRows t;
        Due a, b, c;
        t.Named(1, L"a", a);
        t.ListEnd(b);
        t.Clear();
        t.Checked(1, L"a", false, c);
        check(!c.listEnd && !t.Find(1), "a cleared table drops the held end and the late check");
    }
    {
        GuestRows t;
        Due due;
        t.ListEnd(due);
        for (uint32_t i = 1; i <= kRowsMax; ++i) t.Add(i, IdOf(i), 1, due);
        check(!t.Add(1000, IdOf(1000), 1, due), "a row past the bound of rows is dropped");
        check(t.Add(1, IdOf(1), 1, due), "a row the guest holds may be told again");
        t.Clear();
        const uint32_t half = static_cast<uint32_t>(kRowsMaxBytes / 2);
        t.Add(1, IdOf(1), half, due);
        t.Add(2, IdOf(2), half, due);
        check(!t.Add(3, IdOf(3), 1, due), "a row past the bound of bytes is dropped");
        t.Clear();
        for (uint32_t i = 0; i < kGuestNamesMax; ++i) t.Named(i + 1, L"a", due);
        check(!t.Named(10000, L"a", due), "the names a guest checks are bounded");
    }
    {
        GuestRows t;
        Due a, b, c;
        t.ListEnd(a);
        t.Add(1, IdOf(9), 10, a);
        t.Add(2, IdOf(9), 10, a);
        t.Named(1, L"a", b);
        t.Checked(1, L"a", true, c);
        check(c.withdraw.empty(), "a file another row still offers is not withdrawn");
    }
}

void TreeRows(Checker& check) {
    const std::wstring& data = ue_wrap::paths::ModDataDir();
    if (data.empty()) return;  // no mod data folder: there is no work area either
    std::error_code ec;
    const fs::space_info disk = fs::space(data, ec);
    if (ec || disk.available < kTreeKeepFreeBytes + (1u << 20)) return;  // a disk the work area refuses says nothing of it
    const fs::path root = fs::path(data) / L"printer_models_selftest";
    fs::create_directories(root / L"dead" / L"out", ec);
    std::ofstream(root / L"dead" / L"lock") << "";
    std::ofstream(root / L"dead" / L"out" / L"file") << "x";
    fs::create_directories(root / L"nolock" / L"out", ec);
    fs::create_directories(root / L"empty", ec);

    Tree tree;
    check(tree.Open(root) && fs::exists(tree.Folder() / L"lock", ec), "the work area is made with its lock");
    const std::vector<uint8_t> bytes = {1, 2, 3, 4};
    std::vector<uint8_t> back;
    check(tree.Write(fs::path(L"in") / L"a", bytes) && tree.Read(fs::path(L"in") / L"a", 4, back) && back == bytes &&
              tree.Bytes() == 4,
          "a file is written under it and read back");
    check(tree.Write(fs::path(L"in") / L"a", bytes) && tree.Bytes() == 4, "a file written again is counted once");
    check(!tree.Read(fs::path(L"in") / L"a", 3, back), "a file of another length is not read");
    check(!tree.Write(fs::path(std::wstring(kTreeMaxPathChars, L'n')), bytes), "a path past 300 characters is refused");
    check(tree.Write(fs::path(L"tmp") / L"t" / L"b", bytes) &&
              tree.Publish(fs::path(L"tmp") / L"t", fs::path(L"m") / L"meshes" / L"t") &&
              tree.Exists(fs::path(L"m") / L"meshes" / L"t" / L"b"),
          "a temporary folder is renamed into place");
    tree.DropFolder(L"m");
    check(!tree.Exists(L"m") && tree.Bytes() == 4, "a dropped folder takes its bytes off the count");

    Tree::Sweep(root);
    check(!fs::exists(root / L"dead", ec) && !fs::exists(root / L"empty", ec), "a dead process's folder is swept");
    check(fs::exists(root / L"nolock", ec) && tree.Exists(fs::path(L"in") / L"a"),
          "a folder with no lock that holds something, and one whose lock is held, stay");
    tree.Empty();
    check(tree.Bytes() == 0 && !tree.Exists(L"in") && tree.Exists(L"lock"), "emptied, the folder keeps its lock alone");

    tree.Close();
    Tree::Sweep(root);
    fs::remove_all(root, ec);
}

}  // namespace

void CrossingRows(Checker& check) {
    BoundaryRows(check);
    HostRowsRows(check);
    GuestRowsRows(check);
    TreeRows(check);
}

}  // namespace coop::printer_model::selftest
