// coop/player/player_profile_world_selftest.cpp -- the boot selftest of the store's own rules (player_profile_world.h):
// the order of a counted save's cut, the follow and what it leaves behind, a new save and a copy taking a name. On
// scratch folders of made-up profiles and a world the case names; the store's own world is not touched.

#include "player_profile_files.h"     // co-located: a profile file's text
#include "player_profile_selftest.h"  // co-located: a case's folder, a held file and the count
#include "player_profile_world.h"     // co-located: what is under test

#include <string>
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
}

}  // namespace

void Worlds(const fs::path& root, int& passed, int& total) {
    Copying(root, passed, total);
}

}  // namespace coop::player_profile_store::selftest
