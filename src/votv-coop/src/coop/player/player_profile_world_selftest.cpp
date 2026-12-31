// coop/player/player_profile_world_selftest.cpp -- the boot selftest of the store's own rules (player_profile_world.h):
// the order of a counted save's cut, the follow and what it leaves behind, a new save and a copy taking a name, a player
// held back, the save's own record. On scratch folders of made-up profiles and a world the case names; the store's own
// world is not touched.

#include "player_profile_files.h"     // co-located: a profile file's text
#include "player_profile_selftest.h"  // co-located: a case's folder, a held file and the count
#include "player_profile_world.h"     // co-located: what is under test

#include "coop/player/player_profile_store.h"  // kPaidAwardsId, the save record's id

#include <string>
#include <system_error>
#include <vector>

namespace coop::player_profile_store::selftest {
namespace {

namespace fs = std::filesystem;

using record::Kind;
using world::Frozen;
using world::World;

const std::string kGuid = kName.substr(0, 32);
const std::vector<uint8_t> kOld{1}, kMid{2}, kNew{3};

// The case's own names for the slot locks, so no game's is taken.
std::wstring Scope() { return L"selftest.world." + std::to_wstring(::GetCurrentProcessId()) + L"."; }

// A set on disk: its record and the one profile.
void PutWhole(const Case& c, const wchar_t* slot, const std::vector<uint8_t>& blob) {
    c.PutRecord(slot, "state=whole\ncut=1\n");
    c.PutSet(slot, files::FileText(blob, "n").c_str());
}

// The profile a set's file holds is `blob`.
bool Holds(const Case& c, const wchar_t* slot, const std::vector<uint8_t>& blob) {
    std::vector<uint8_t> there;
    return files::ParseBlobFile(c.Slot(slot) / kGuidFile, there) && there == blob;
}

// What a save freezes: the one profile as `blob`.
std::vector<Frozen> Cuts(const std::vector<uint8_t>& blob) { return {Frozen{kGuid, blob, "n"}}; }

// A world loaded from `slot`, whose set is made sure of.
bool Load(World& world, const Case& c, uint32_t serial, const wchar_t* slot) {
    world.Enter(serial, slot);
    return world.Ready(c.at, true);
}

// Closes a held file; false when it could not be held in the first place.
bool Release(HANDLE held) { return held != INVALID_HANDLE_VALUE && ::CloseHandle(held); }

// What a counted save leaves under the names it takes and passes by.
void Following(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    {
        // Owed to the main save, then a quicksave takes a newer state, then the main save again: to the byte.
        Case c = Make(root, L"w-newer");
        PutWhole(c, L"A", kOld);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A");
        const HANDLE held = Hold(c.Slot(L"A") / kGuidFile, FILE_SHARE_READ);
        world.Cut(c.at, L"A", Cuts(kMid));
        const bool owed = loaded && world.Owed(kGuid) && Holds(c, L"A", kOld);
        world.Cut(c.at, L"A_SUB_0", Cuts(kNew));
        world.Cut(c.at, L"A", {});
        const bool released = Release(held);
        world.Retry(c.at, true);
        check(owed && released && Holds(c, L"A", kNew) && Holds(c, L"A_SUB_0", kNew) && !world.Pending(),
              "bytes owed from an earlier save are written over the newer set followed to the same name");
    }
    {
        // The follow stops before its first step: the folder it did not reach may not stay whole with its older set.
        Case c = Make(root, L"w-early");
        PutWhole(c, L"A", kOld);
        PutWhole(c, L"A_SUB_1", kNew);
        c.Save(L"A_SUB_1", 2);
        c.Save(L"A", 1);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A_SUB_1");
        const HANDLE held = Hold(c.Slot(L"A_SUB_1") / record::kFileName, 0);
        world.Cut(c.at, L"A", {});
        const bool behind = loaded && c.KindOf(L"A") == Kind::Behind;
        const bool released = Release(held);
        World again(Scope());
        const bool reloaded = Load(again, c, 2, L"A");
        check(behind && released && reloaded && Holds(c, L"A", kNew),
              "a save the set did not reach is read with its older set");
    }
    {
        // The folder cannot even be marked: the mark is owed past the world, and the save is not read before it stands.
        Case c = Make(root, L"w-mark");
        PutWhole(c, L"A", kOld);
        PutWhole(c, L"A_SUB_1", kNew);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A_SUB_1");
        const HANDLE source = Hold(c.Slot(L"A_SUB_1") / record::kFileName, 0);
        const HANDLE target = Hold(c.Slot(L"A") / record::kFileName, FILE_SHARE_READ);
        world.Cut(c.at, L"A", {});
        const bool stale = loaded && c.KindOf(L"A") == Kind::Whole && world.Pending();
        const bool waits = !Load(world, c, 2, L"A");
        const bool elsewhere = Load(world, c, 3, L"other");
        const bool released = Release(target);
        world.Retry(c.at, true);
        const bool marked = c.KindOf(L"A") == Kind::Behind && !world.Pending();
        check(stale && released && Release(source) && waits && elsewhere && marked,
              "a mark that could not be written is given up, or its folder is read before it");
    }
    {
        // A save of the name while its mark is still owed keeps the mark: the set is brought once the folder can say so.
        Case c = Make(root, L"w-mark-saved");
        PutWhole(c, L"A", kOld);
        PutWhole(c, L"A_SUB_1", kNew);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A_SUB_1");
        const HANDLE held = Hold(c.Slot(L"A") / record::kFileName, FILE_SHARE_READ);
        world.Cut(c.at, L"A", {});
        const bool waits = !Load(world, c, 2, L"A");
        world.Cut(c.at, L"A", {});
        const bool released = Release(held);
        check(loaded && waits && released && world.Ready(c.at, true) && Holds(c, L"A", kNew),
              "a save of the name throws away the mark its folder is owed");
    }
    {
        // The same through another name and back.
        Case c = Make(root, L"w-mark-detour");
        PutWhole(c, L"A", kOld);
        PutWhole(c, L"A_SUB_1", kNew);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A_SUB_1");
        const HANDLE held = Hold(c.Slot(L"A") / record::kFileName, FILE_SHARE_READ);
        world.Cut(c.at, L"A", {});
        const bool waits = !Load(world, c, 2, L"A");
        world.Cut(c.at, L"A_SUB_2", {});
        world.Cut(c.at, L"A", {});
        const bool released = Release(held);
        check(loaded && waits && released && world.Ready(c.at, true) && Holds(c, L"A", kNew),
              "a save back to the name throws away the mark its folder is owed");
    }
    {
        // A line passed on that names the written save itself, which has moved on since: that folder is left behind.
        Case c = Make(root, L"w-names-itself");
        c.PutRecord(L"L", "state=behind\nfrom=B\ncut=1\nadopt=0\n");
        c.PutRecord(L"B", "state=whole\ncut=2\n");
        c.PutSet(L"B", files::FileText(kNew, "n").c_str());
        World world(Scope());
        const HANDLE held = Hold(c.Slot(L"L") / record::kFileName, FILE_SHARE_READ);
        const bool waits = !Load(world, c, 1, L"L");
        world.Cut(c.at, L"B", {});
        std::string line;
        const bool said = files::Slurp(c.Slot(L"B") / record::kFileName, line) &&
                          line == "state=behind\nfrom=L\ncut=\nadopt=0\n";
        const bool released = Release(held);
        check(waits && released && said, "a folder whose set has moved on is taken as holding the line's");
    }
    {
        // A new save takes the name a follow was still going to.
        Case c = Make(root, L"w-new-name");
        PutWhole(c, L"A_SUB_0", kOld);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A_SUB_0");
        const HANDLE held = Hold(c.Slot(L"A_SUB_0") / record::kFileName, 0);
        world.Cut(c.at, L"A", {});
        const bool owed = loaded && world.Pending();
        world.Forget(c.at, L"A");
        const bool released = Release(held);
        world.Retry(c.at, true);
        std::error_code ec;
        check(owed && released && c.KindOf(L"A") == Kind::Whole && !fs::exists(c.Slot(L"A") / kGuidFile, ec) && !ec &&
                  !world.Pending(),
              "a follow still owed fills a new save's folder with the old world's set");
    }
    {
        // Another game writes a folder this world had brought: its files are kept when the set goes there again.
        Case c = Make(root, L"w-foreign");
        PutWhole(c, L"s1", kOld);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"s1");
        world.Cut(c.at, L"s2", {});
        const std::string theirs = files::FileText(kMid, "n");
        c.PutRecord(L"s1", "state=whole\ncut=99\n");
        c.PutSet(L"s1", theirs.c_str());
        world.Cut(c.at, L"s1", {});
        bool kept = false;
        for (const std::string& line : c.All()) kept = kept || line == "s1.kept-/" + kName + "=" + theirs;
        check(loaded && kept && Holds(c, L"s1", kOld), "a file another game wrote is replaced without a kept copy");
    }
}

// The save the world's own set stands under is replaced by another: by a new one, by a copy of a third, or by a new one
// before the set there was reached.
void Replacing(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    const std::string mine = files::FileText(kOld, "n");
    enum class By { New, Copy, NewUnreached };
    for (const By by : {By::New, By::Copy, By::NewUnreached}) {
        const bool copied = by == By::Copy, unreached = by == By::NewUnreached;
        Case c = Make(root, copied ? L"w-replaced-copy" : unreached ? L"w-replaced-unreached" : L"w-replaced");
        c.PutRecord(L"A", "state=whole\ncut=1\n");
        c.PutSet(L"A", mine.c_str());
        PutWhole(c, L"B", kNew);
        World world(Scope());
        const HANDLE held = unreached ? Hold(c.Slot(L"A") / record::kFileName, 0) : INVALID_HANDLE_VALUE;
        const bool loaded = Load(world, c, 1, L"A") != unreached && Release(held) == unreached;
        if (copied) {
            world.Duplicate(c.at, L"B", L"A", true);
        } else {
            world.Forget(c.at, L"A");
            PutWhole(c, L"A", kNew);  // the new save's own guests
        }
        world.Cut(c.at, L"S", {});
        bool kept = false;
        for (const std::string& line : c.All()) kept = kept || line == "A.kept-/" + kName + "=" + mine;
        std::error_code ec;
        check(loaded && kept && Holds(c, L"A", kNew) && !fs::exists(c.Slot(L"S") / kGuidFile, ec) && !ec,
              copied      ? "a copy that took the name of the world's own set is brought on with its next save"
              : unreached ? "a new save that took the name before the world's set was reached is brought on"
                          : "a new save that took the name of the world's own set is brought on with its next save");
    }
}

// What a write of a profile does with the file that is there.
void Writing(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    Case c = Make(root, L"w-write");
    const fs::path file = c.Slot(L"s") / kGuidFile, bak = fs::path(file).concat(L".bak");
    std::string why;
    {
        c.PutSet(L"s", files::FileText(kOld, "n").c_str());
        coop::atomic_file::scratch::Put(bak, files::FileText(kMid, "n").c_str());
        const HANDLE held = Hold(bak, FILE_SHARE_READ);
        const bool refused = !files::WriteProfile(file, kNew, "n", why);
        const bool stayed = Holds(c, L"s", kOld);
        check(Release(held) && refused && stayed, "a profile is replaced though its copy cannot be made");
        std::vector<uint8_t> copy;
        check(files::WriteProfile(file, kNew, "n", why) && Holds(c, L"s", kNew) && files::ParseBlobFile(bak, copy) &&
                  copy == kOld,
              "a write does not keep the generation before it");
    }
    {
        // Opens for nobody: what it holds is not known.
        const HANDLE held = Hold(file, FILE_SHARE_DELETE);
        const bool refused = !files::WriteProfile(file, kMid, "n", why);
        check(Release(held) && refused && Holds(c, L"s", kNew), "a profile that cannot be opened is replaced");
    }
    {
        c.PutSet(L"s", "junk");
        const bool written = files::WriteProfile(file, kMid, "n", why);
        const std::string start = "s/" + kName + ".unread-", end = "=junk";
        bool kept = false;
        for (const std::string& line : c.All())
            kept = kept || (line.rfind(start, 0) == 0 && line.size() > end.size() &&
                            line.compare(line.size() - end.size(), end.size(), end) == 0);
        check(written && kept && Holds(c, L"s", kMid), "a file that does not read is written over");
    }
}

// The game's save list copies a save.
void Copying(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    {
        // What the source is owed is written before the copy is made.
        Case c = Make(root, L"w-copy-owed");
        PutWhole(c, L"A", kOld);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A");
        const HANDLE held = Hold(c.Slot(L"A") / kGuidFile, FILE_SHARE_READ);
        world.Cut(c.at, L"A", Cuts(kNew));
        const bool owed = loaded && world.Owed(kGuid) && Holds(c, L"A", kOld);
        const bool released = Release(held);
        world.Duplicate(c.at, L"A", L"A_0", true);
        check(owed && released && Holds(c, L"A_0", kNew) && Holds(c, L"A", kNew),
              "a copy of a save is made before what its source is owed is written");
    }
    {
        // What still does not land is owed to the copy too.
        Case c = Make(root, L"w-copy-stuck");
        PutWhole(c, L"A", kOld);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A");
        const HANDLE held = Hold(c.Slot(L"A") / kGuidFile, FILE_SHARE_READ);
        world.Cut(c.at, L"A", Cuts(kNew));
        world.Duplicate(c.at, L"A", L"A_0", true);
        const bool stuck = loaded && c.KindOf(L"A_0") == Kind::Whole && Holds(c, L"A", kOld);
        const bool released = Release(held);
        world.Retry(c.at, true);
        check(stuck && released && Holds(c, L"A_0", kNew) && Holds(c, L"A", kNew) && !world.Pending(),
              "a copy of a save keeps an older state than its source is owed");
    }
    {
        // A deleted save of the copy's name was owed: that ends first.
        Case c = Make(root, L"w-copy-deleted");
        PutWhole(c, L"A_0", kOld);
        PutWhole(c, L"A", kNew);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A_0");
        const HANDLE held = Hold(c.Slot(L"A_0") / kGuidFile, FILE_SHARE_READ);
        world.Cut(c.at, L"A_0", Cuts(kMid));
        const bool owed = loaded && world.Owed(kGuid) && Load(world, c, 2, L"A");
        world.Duplicate(c.at, L"A", L"A_0", true);
        const bool released = Release(held);
        world.Retry(c.at, true);
        check(owed && released && sets::Resolve(c.at, L"A_0") == sets::Resolved::Ready && Holds(c, L"A_0", kNew),
              "what a deleted save was owed is written into a copy that took its name");
    }
    {
        // The source gives no set: the copy's folder may not stay whole with a deleted save's set of its name.
        Case c = Make(root, L"w-copy-nothing");
        PutWhole(c, L"A", kNew);
        PutWhole(c, L"A_0", kOld);
        World world(Scope());
        const HANDLE held = Hold(c.Slot(L"A") / record::kFileName, 0);
        world.Duplicate(c.at, L"A", L"A_0", false);
        std::string line;
        const bool said = files::Slurp(c.Slot(L"A_0") / record::kFileName, line) &&
                          line == "state=behind\nfrom=A\ncut=\nadopt=0\n";
        const bool released = Release(held);
        std::error_code ec;
        check(released && said && sets::Resolve(c.at, L"A_0") == sets::Resolved::Ready &&
                  !fs::exists(c.Slot(L"A_0") / kGuidFile, ec) && !ec,
              "a copy that got no set keeps a deleted save's");
    }
    {
        // The copy is owed its line and its bytes: it is finished from the source before the source's write moves it on.
        Case c = Make(root, L"w-copy-order");
        const fs::path second = L"fedcba9876543210fedcba9876543210.json";
        PutWhole(c, L"A", kOld);
        coop::atomic_file::scratch::Put(c.Slot(L"A") / second, files::FileText(kMid, "n").c_str());
        c.PutRecord(L"A_0", "state=whole\ncut=7\n");
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A");
        const HANDLE source = Hold(c.Slot(L"A") / kGuidFile, FILE_SHARE_READ);
        world.Cut(c.at, L"A", Cuts(kNew));
        const HANDLE copy = Hold(c.Slot(L"A_0") / record::kFileName, FILE_SHARE_READ);
        world.Duplicate(c.at, L"A", L"A_0", true);
        const bool stuck = loaded && world.Owed(kGuid) && c.KindOf(L"A_0") == Kind::Whole;
        const bool sourceFree = Release(source);
        const bool copyFree = Release(copy);
        world.Retry(c.at, true);
        std::error_code ec;
        check(stuck && sourceFree && copyFree && Holds(c, L"A_0", kNew) && fs::exists(c.Slot(L"A_0") / second, ec),
              "a copy owed its line is tried after its source, and loses the rest of the set");
    }
}

// A player held back stays so for the world, whatever their file does next.
void HoldingBack(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    Case c = Make(root, L"w-held-back");
    PutWhole(c, L"A", kNew);
    World world(Scope());
    const bool loaded = Load(world, c, 1, L"A");
    std::vector<uint8_t> out;
    const HANDLE held = Hold(c.Slot(L"A") / kGuidFile, 0);
    const bool busy = loaded && world.Get(c.at, true, kGuid, nullptr, out) == Found::Busy;
    const bool first = world.HoldBack(kGuid, Why::CannotOpen).second;
    const std::pair<Why, bool> again = world.HoldBack(kGuid, Why::Newer);
    const bool released = Release(held);
    check(busy, "a profile another program holds is not waited for");
    check(first && !again.second && again.first == Why::CannotOpen, "a later reason takes the first one's place");
    check(released && world.Get(c.at, true, kGuid, nullptr, out) == Found::HeldBack && Holds(c, L"A", kNew),
          "a player held back is read once their file opens");
    const bool next = Load(world, c, 2, L"A");
    out.clear();
    check(next && world.Get(c.at, true, kGuid, nullptr, out) == Found::Yes && out == kNew,
          "a player held back stays so in another world");
}

// The save's own record (kPaidAwardsId) beside the profiles: it keeps step with the world and is no player's.
void Recording(const fs::path& root, int& passed, int& total) {
    const auto check = [&](bool ok, const char* what) { Verdict(ok, what, passed, total); };
    const std::string id = kPaidAwardsId;
    const fs::path name = std::wstring(id.begin(), id.end()) + L".json";
    const auto put = [&](const Case& c, const wchar_t* slot, const std::vector<uint8_t>& blob) {
        coop::atomic_file::scratch::Put(c.Slot(slot) / name, files::FileText(blob, "").c_str());
    };
    const auto holds = [&](const Case& c, const wchar_t* slot, const std::vector<uint8_t>& blob) {
        std::vector<uint8_t> there;
        return files::ParseBlobFile(c.Slot(slot) / name, there) && there == blob;
    };
    const auto lacks = [&](const Case& c, const wchar_t* slot) {
        std::error_code ec;
        return !fs::exists(c.Slot(slot) / name, ec) && !ec;
    };
    const auto cuts = [&](const std::vector<uint8_t>& blob) { return std::vector<Frozen>{Frozen{id, blob, ""}}; };
    {
        Case c = Make(root, L"w-record");
        c.PutRecord(L"A", "state=whole\ncut=1\n");
        put(c, L"A", kOld);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A");
        world.Cut(c.at, L"A_SUB_0", cuts(kMid));
        const bool followed = holds(c, L"A_SUB_0", kMid);
        world.Cut(c.at, L"A", {});
        check(loaded && followed && holds(c, L"A", kMid), "a set of the record alone does not go to a quicksave and back");
    }
    {
        Case c = Make(root, L"w-record-alone");
        put(c, L"L", kOld);
        c.PutRecord(L"M", "state=whole\ncut=1\n");
        put(c, L"M", kOld);
        c.Save(L"M", 2);
        c.Save(L"M_SUB_0", 1);
        check(c.KindOf(L"L") == Kind::Unknown, "a folder of the record alone is read as an older build's set");
        check(sets::Resolve(c.at, L"M_SUB_0") == sets::Resolved::Ready && sets::Untold(c.at, L"M_SUB_0").empty() &&
                  lacks(c, L"M_SUB_0"),
              "a set of the record alone is taken by a save that has none");
    }
    {
        // An adoption at once, and one finished at a later load.
        Case c = Make(root, L"w-record-adopt");
        PutWhole(c, L"M", kNew);
        put(c, L"M", kOld);
        c.PutRecord(L"M_SUB_1", "state=behind\nfrom=M\ncut=1\nadopt=1\n");
        c.Save(L"M", 3);
        c.Save(L"M_SUB_0", 2);
        const bool adopted = sets::Resolve(c.at, L"M_SUB_0") == sets::Resolved::Ready && Holds(c, L"M_SUB_0", kNew) &&
                             sets::Resolve(c.at, L"M_SUB_1") == sets::Resolved::Ready && Holds(c, L"M_SUB_1", kNew);
        check(adopted && lacks(c, L"M_SUB_0") && lacks(c, L"M_SUB_1") && holds(c, L"M", kOld),
              "an adoption takes the other save's record");
    }
    {
        // A record that cannot be written is owed and tried again, with no line to the host.
        Case c = Make(root, L"w-record-owed");
        c.PutRecord(L"A", "state=whole\ncut=1\n");
        put(c, L"A", kOld);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A");
        const HANDLE held = Hold(c.Slot(L"A") / name, FILE_SHARE_READ);
        world.Cut(c.at, L"A", cuts(kNew));
        const bool owed = loaded && world.Pending() && holds(c, L"A", kOld) && world.TakeStorageNews() == Storage::Quiet;
        const bool released = Release(held);
        world.Retry(c.at, true);
        check(owed && released && holds(c, L"A", kNew) && !world.Pending() && world.TakeStorageNews() == Storage::Quiet,
              "a record still owed is told to the host, or not written again");
    }
    {
        // The game's copy of the save, a backup of it and a new save under its name: the record goes where the profiles go.
        Case c = Make(root, L"w-record-save");
        PutWhole(c, L"A", kNew);
        put(c, L"A", kOld);
        World world(Scope());
        const bool loaded = Load(world, c, 1, L"A");
        world.Duplicate(c.at, L"A", L"A_0", true);
        check(loaded && holds(c, L"A_0", kOld) && holds(c, L"A", kOld), "a copy of the save does not take the record");
        std::vector<SetFiles> taken;
        bool listed = false;
        if (sets::ForBackup(c.at, L"A", taken))
            for (const SetFiles& set : taken)
                for (const fs::path& file : set.files) listed = listed || file == c.Slot(L"A") / name;
        check(listed, "a backup does not list the record");
        const size_t moved = world.Forget(c.at, L"A");
        std::error_code ec;
        bool aside = false;
        for (const std::string& line : c.All()) aside = aside || line.find("A.kept-/" + id + ".json=") == 0;
        check(moved == 2 && aside && lacks(c, L"A") && !fs::exists(c.Slot(L"A") / kGuidFile, ec) && !ec,
              "a new save under the name starts with the record, or loses it");
    }
}

}  // namespace

void Worlds(const fs::path& root, int& passed, int& total) {
    Following(root, passed, total);
    Writing(root, passed, total);
    Copying(root, passed, total);
    Replacing(root, passed, total);
    HoldingBack(root, passed, total);
    Recording(root, passed, total);
}

}  // namespace coop::player_profile_store::selftest
