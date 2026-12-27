// coop/skin_import/skin_import.cpp -- see coop/skin_import/skin_import.h.

#include "coop/skin_import/skin_import.h"

#include "file_stem.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/dev/skin_import_red.h"
#include "coop/mod_data/data_place.h"
#include "coop/net/sha256.h"
#include "coop/player/local_body.h"
#include "coop/player/skin_registry.h"
#include "coop/skin_file/skin_file.h"
#include "coop/skin_file/skin_library.h"
#include "coop/skin_file/skin_worker.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <windows.h>  // deleting a file through the handle that judged it

#include <algorithm>
#include <array>
#include <deque>
#include <fstream>
#include <system_error>
#include <utility>
#include <vector>

namespace coop::skin_import {
namespace {

namespace fs  = std::filesystem;
namespace CV  = coop::skin_convert;
namespace GT  = ue_wrap::game_thread;
namespace LB  = coop::local_body;
namespace RED = coop::dev::skin_import_red;
namespace LIB = coop::skin_file::library;
namespace SF  = coop::skin_file;
namespace W   = coop::skin_file::worker;

constexpr int kNamesTried = 99;  // `<stem>`, then `<stem> 2` and so on

using Id = std::array<uint8_t, 32>;

// ---- files ----

enum class Got : uint8_t { Ok, Absent, Not };

// At most `most` + 1 bytes of a regular file, so that a larger one is seen to be larger; a link is not followed.
Got ReadBounded(const fs::path& path, size_t most, std::vector<uint8_t>& out) {
    out.clear();
    std::error_code ec;
    const fs::file_type type = fs::symlink_status(path, ec).type();
    if (type == fs::file_type::not_found) return Got::Absent;
    if (type != fs::file_type::regular) return Got::Not;
    std::ifstream in(path, std::ios::binary);
    if (!in) return Got::Not;
    std::vector<char> chunk(1u << 20);
    while (in && out.size() <= most) {
        in.read(chunk.data(), static_cast<std::streamsize>((std::min)(chunk.size(), most + 1 - out.size())));
        out.insert(out.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(in.gcount()));
    }
    return in.bad() ? Got::Not : Got::Ok;
}

bool IdOf(const std::vector<uint8_t>& bytes, Id& id) {
    return coop::net::Sha256(bytes.data(), bytes.size(), id.data());
}

// The skin name of a file's bytes, empty when they cannot be hashed.
std::string NameOfBytes(const std::vector<uint8_t>& bytes) {
    Id id{};
    return IdOf(bytes, id) ? coop::skins::FileSkinName(id) : std::string();
}

bool IsFileOf(const fs::path& path, const Id& id) {
    std::vector<uint8_t> bytes;
    Id of{};
    return ReadBounded(path, SF::kMaxBytes, bytes) == Got::Ok && IdOf(bytes, of) && of == id;
}

std::wstring Wide(const std::string& utf8) { return coop::text::FromUtf8Lossy(utf8.data(), utf8.size()); }

// The player's skins folder; empty when the mod has no folder.
fs::path SkinsDir() {
    const std::wstring& data = coop::data_place::PersonalDir();
    return data.empty() ? fs::path() : fs::path(data) / L"skins";
}

// `bytes`, a checked skin file, into the folder under the name of `title`. Nothing is written when the folder holds the
// same bytes: in a file the library lists, or at a name this one would take.
End WriteNew(const std::vector<uint8_t>& bytes, const std::string& title, std::string& leaf) {
    Id id{};
    if (!IdOf(bytes, id)) return End::NoMemory;
    const fs::path dir = SkinsDir();
    if (dir.empty()) return End::CannotWrite;
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) return End::CannotWrite;

    const bool lookForSame = !RED::Is(RED::Arm::NoHeld);
    for (const LIB::Entry& e : LIB::Entries()) {
        if (!lookForSame) break;
        if (e.state != LIB::State::Ready || e.id != id || !IsFileOf(dir / Wide(e.file), id)) continue;
        leaf = e.file;
        return End::Held;
    }
    const std::wstring stem = FileStem(title);
    const std::string_view view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    for (int n = 1; n <= kNamesTried; ++n) {
        const std::wstring name = stem + (n > 1 ? L" " + std::to_wstring(n) : std::wstring()) + L".mvskin";
        const fs::path target = dir / name;
        leaf = coop::text::ToUtf8(name);
        if (fs::symlink_status(target, ec).type() == fs::file_type::not_found) {
            const coop::atomic_file::Result r = coop::atomic_file::Write(target, view, coop::atomic_file::Mode::CreateOnly,
                                                                         coop::atomic_file::Sync::ToDisk);
            if (r.ok()) return End::Made;
            if (!coop::atomic_file::TargetExisted(r)) {
                UE_LOGW("skin_import: %s was not written: %s", ue_wrap::log::Text(leaf).c_str(),
                        coop::atomic_file::Describe(r).c_str());
                break;
            }
        }
        if (lookForSame && IsFileOf(target, id)) return End::Held;
    }
    leaf.clear();
    return End::CannotWrite;
}

// Kept: the file holds something else by now. Failed: it may hold what it did, and it stays.
enum class Deleted : uint8_t { Yes, Kept, Failed };
enum class Judged : uint8_t { Same, Other, Unread };

Deleted Stays(DWORD error) {
    UE_LOGW("skin_import: a skin's file could not be removed and stays (Windows error %lu)", error);
    return Deleted::Failed;
}

// Removes `path` when `judge` still takes it for the file asked about. The file is held while it is judged, with no
// write shared, so what is removed is what was judged.
template <class Judge>
Deleted DeleteJudged(const fs::path& path, Judge judge) {
    const HANDLE h = ::CreateFileW(path.c_str(), GENERIC_READ | DELETE, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                   FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const DWORD error = ::GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? Deleted::Yes : Stays(error);
    }
    struct Closed {
        HANDLE h;
        ~Closed() { ::CloseHandle(h); }
    } closed{h};
    BY_HANDLE_FILE_INFORMATION info{};
    if (!::GetFileInformationByHandle(h, &info)) return Stays(::GetLastError());
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) {
        UE_LOGW("skin_import: a skin's file is a link or a folder and stays");
        return Deleted::Failed;
    }
    DWORD error = ERROR_SUCCESS;
    const Judged judged = judge(h, error);
    if (judged == Judged::Unread) return Stays(error);
    if (judged == Judged::Other) return Deleted::Kept;
    FILE_DISPOSITION_INFO mark{TRUE};
    return ::SetFileInformationByHandle(h, FileDispositionInfo, &mark, sizeof mark) ? Deleted::Yes
                                                                                    : Stays(::GetLastError());
}

// Removes a file of the skin `skin`: its bytes are hashed again, and a file that holds other bytes by now stays.
Deleted DeleteSkinFile(const fs::path& path, const std::string& skin) {
    return DeleteJudged(path, [&skin](HANDLE h, DWORD& error) {
        std::vector<uint8_t> bytes(SF::kMaxBytes + 1);
        size_t got = 0;
        for (DWORD n = 0; got < bytes.size(); got += n) {
            if (!::ReadFile(h, bytes.data() + got, static_cast<DWORD>(bytes.size() - got), &n, nullptr)) {
                error = ::GetLastError();
                return Judged::Unread;
            }
            if (n == 0) break;
        }
        if (got > SF::kMaxBytes) return Judged::Other;
        bytes.resize(got);
        if (RED::Is(RED::Arm::BlindDelete)) return Judged::Same;
        const std::string name = NameOfBytes(bytes);
        if (name.empty()) return Judged::Unread;
        return name == skin ? Judged::Same : Judged::Other;
    });
}

// ---- answers ----

std::vector<std::function<void()>> g_waiting;  // game thread: what runs after the walk in hand

void OnNews(LIB::News news) {
    if (news != LIB::News::WalkEnd || LIB::Walking()) return;  // a walk asked for since is still to come
    std::vector<std::function<void()>> due;
    due.swap(g_waiting);
    for (const std::function<void()>& fn : due) fn();
}

// The folder walked for `pick`, then `fn`. Game thread.
void AfterWalk(const std::string& pick, std::function<void()> fn) {
    g_waiting.push_back(std::move(fn));
    LIB::Refresh(pick);
}

void Tell(const DoneFn& done, Outcome out) {
    LIB::State state{};
    out.pastList = !out.skin.empty() && !LIB::Find(out.skin, state);
    if (done) done(out);
}

// `out` told on the game thread; with `moved`, once the folder has been walked. Any thread.
void Answer(Outcome out, DoneFn done, bool moved) {
    GT::Post([out = std::move(out), done = std::move(done), moved] {
        if (!moved) {
            if (done) done(out);
            return;
        }
        AfterWalk(LB::LocalSkinName(), [out, done] { Tell(done, out); });
    });
}

// An order's answer, told however its job ends.
struct Back {
    Outcome out;
    DoneFn done;
    bool moved = false;   // files of the folder may have moved: it is walked before the answer
    bool handed = false;  // a later step answers
    ~Back() {
        if (!handed) Answer(std::move(out), std::move(done), moved);
    }
};

// ---- one order after another ----

std::deque<std::function<void()>> g_orders;  // game thread: the orders not started
bool g_running = false;                      // game thread: from an order's start until its `done` has returned

void StartNext() {
    if (g_running || g_orders.empty()) return;
    g_running = true;
    const std::function<void()> order = std::move(g_orders.front());
    g_orders.pop_front();
    order();
}

void OrderEnded() {
    g_running = false;
    StartNext();
}

// `start` runs once every order before it has been answered; what it is given answers this one. Game thread.
void Take(std::function<void(DoneFn)> start, DoneFn done) {
    if (RED::Is(RED::Arm::NoOrder)) {  // [dev] orders run beside each other
        start(std::move(done));
        return;
    }
    g_orders.push_back([start = std::move(start), done = std::move(done)] {
        start([done](const Outcome& out) {
            GT::Post(&OrderEnded);  // runs when this task is over, so after `done`
            if (done) done(out);
        });
    });
    StartNext();
}

// ---- import ----

const char* EndWord(End end) {
    static const char* const kWords[] = {"made",      "held",      "refused", "cannot read", "cannot write",
                                         "old stays", "no memory", "stopped"};
    return kWords[static_cast<size_t>(end)];
}

void RunImport(const Order& order, Outcome& out, bool& moved) {
    std::vector<uint8_t> model, textures;
    if (ReadBounded(order.mdl, CV::kModelBytesMax, model) != Got::Ok) {
        out.end = End::CannotRead;
        return;
    }
    CV::Options options;
    options.title = CV::CleanTitle(order.title);
    options.adult = order.adult;
    options.cancel = &W::StopFlag();
    CV::Result result;
    CV::Refusal why = CV::Convert(model.data(), model.size(), nullptr, 0, options, result);
    if (why == CV::Refusal::NoTextures) {
        const fs::path beside = order.mdl.parent_path() / (order.mdl.stem().wstring() + L"T.mdl");
        const Got got = ReadBounded(beside, CV::kModelBytesMax, textures);
        if (got == Got::Not) {
            out.end = End::CannotRead;
            out.ofTextures = true;
            return;
        }
        if (got == Got::Ok) {
            why = CV::Convert(model.data(), model.size(), textures.data(), textures.size(), options, result);
        }
    }
    out.why = why;
    out.check = result.check;
    out.notes = result.notes;
    out.ofTextures = result.ofTextures;
    out.tooLarge = why == CV::Refusal::Size && (out.ofTextures ? textures : model).size() > CV::kModelBytesMax;
    if (why == CV::Refusal::Cancelled) out.end = End::Stopped;
    else if (why == CV::Refusal::NoMemory) out.end = End::NoMemory;
    else if (why != CV::Refusal::None) out.end = End::Refused;
    else out.end = WriteNew(result.file, options.title, out.file);
    moved = out.end == End::Made || out.end == End::Held;
    if (out.end == End::Made || out.end == End::Held) out.skin = NameOfBytes(result.file);
    UE_LOGI("skin_import: a model of %zu bytes: %s (%s; a skin of %zu bytes)", model.size(), EndWord(out.end),
            CV::RefusalWord(why, result.check), result.file.size());
}

// ---- rename and remove ----

struct Renaming {
    Outcome out;
    std::vector<fs::path> old;  // the old skin's files, as they stood before the new one was written
    Id id{};                    // the new file's
    bool written = false;       // a file of the new title stands: the old files go
};

// The first of `paths` that still holds the skin, its bytes in `data`; null when none does.
const fs::path* ReadSkin(const std::vector<fs::path>& paths, const std::string& skin, std::vector<uint8_t>& data) {
    for (const fs::path& p : paths)
        if (ReadBounded(p, SF::kMaxBytes, data) == Got::Ok && NameOfBytes(data) == skin) return &p;
    return nullptr;
}

// Whether the bytes pass the skin file's check; when they do not, `out` says why.
bool Passes(const std::vector<uint8_t>& bytes, Outcome& out) {
    SF::Skin parsed;
    const SF::Refusal check = SF::Check(bytes.data(), bytes.size(), parsed);
    if (check == SF::Refusal::None) return true;
    out.end = check == SF::Refusal::NoJudgement ? End::NoMemory : End::Refused;
    if (out.end == End::Refused) {
        out.why = CV::Refusal::Check;
        out.check = check;
    }
    return false;
}

void RunRename(const std::string& skin, const std::string& title, Renaming& r) {
    r.old = LIB::FilesOf(skin);
    std::vector<uint8_t> data;
    const fs::path* const source = ReadSkin(r.old, skin, data);
    if (!source) {
        r.out.end = End::CannotRead;
        return;
    }
    if (!Passes(data, r.out)) return;
    const std::string clean = CV::CleanTitle(title);
    if (!SF::Retitle(data, clean)) {
        r.out.end = End::CannotWrite;
        return;
    }
    if (!Passes(data, r.out)) return;
    if (!IdOf(data, r.id)) return;  // NoMemory
    r.out.skin = coop::skins::FileSkinName(r.id);
    if (r.out.skin == skin) {  // the title it has
        r.out.end = End::Held;
        r.out.file = coop::text::ToUtf8(source->filename().wstring());
        return;
    }
    r.out.end = WriteNew(data, clean, r.out.file);
    r.written = r.out.end == End::Made || r.out.end == End::Held;
    if (r.written) r.out.end = End::Made;
    else r.out.skin.clear();
    UE_LOGI("skin_import: a rename: %s", EndWord(r.out.end));
}

// The old skin's files go once the new file is seen to stand, then the folder is walked. Game thread.
void DropOld(const std::string& skin, Renaming r, DoneFn done) {
    W::Post(W::Queue::Make, [skin, r = std::move(r), done = std::move(done)] {
        Back back{r.out, done, true};
        back.out.end = End::OldStays;  // until every one of them has gone
        if (!RED::Is(RED::Arm::NoOrder) && !IsFileOf(SkinsDir() / Wide(r.out.file), r.id)) {
            back.out = {};  // no skin of the new title to name
            back.out.end = End::CannotWrite;
            return;
        }
        bool stays = false;
        for (const fs::path& p : r.old)
            if (!RED::Is(RED::Arm::KeepOld) && DeleteSkinFile(p, skin) == Deleted::Failed) stays = true;
        if (!stays) back.out.end = End::Made;
    });
}

// The new file is listed: the pick moves to it when the old skin is worn, and the old files go once it has. Game thread.
void MovePick(const std::string& skin, Renaming r, DoneFn done) {
    if (LB::LocalSkinName() != skin) {
        DropOld(skin, std::move(r), std::move(done));
        return;
    }
    LB::RequestSkin(r.out.skin);
    GT::Post([skin, r = std::move(r), done = std::move(done)] {  // behind the pick's own task
        if (LB::LocalSkinName() == r.out.skin) {
            DropOld(skin, r, done);
            return;
        }
        Outcome out = r.out;
        out.end = End::OldStays;  // the new skin is not worn
        Tell(done, std::move(out));
    });
}

}  // namespace

void Install() { LIB::Subscribe(&OnNews); }

void Import(Order order, DoneFn done) {
    Take(
        [order = std::move(order)](DoneFn answer) {
            W::Post(W::Queue::Make, [order, answer = std::move(answer)] {
                Back back{{}, answer};
                RunImport(order, back.out, back.moved);
            });
        },
        std::move(done));
}

void Rename(const std::string& skin, const std::string& title, DoneFn done) {
    Take(
        [skin, title](DoneFn answer) {
            W::Post(W::Queue::Make, [skin, title, answer = std::move(answer)] {
                Back back{{}, answer};
                Renaming r;
                RunRename(skin, title, r);
                if (!r.written) {
                    back.out = std::move(r.out);
                    return;
                }
                GT::Post([skin, r = std::move(r), answer] {
                    // A worn skin's new file is listed past the cap too, so that it can be picked.
                    const bool worn = LB::LocalSkinName() == skin;
                    AfterWalk(worn ? r.out.skin : LB::LocalSkinName(),
                              [skin, r, answer] { MovePick(skin, r, answer); });
                });
                back.handed = true;
            });
        },
        std::move(done));
}

void Remove(const std::string& skin, DoneFn done) {
    Take(
        [skin](DoneFn answer) {
            if (LB::LocalSkinName() == skin) LB::RequestSkin(LB::LocalBackupSkinCopy());
            W::Post(W::Queue::Make, [skin, answer = std::move(answer)] {
                Back back{{}, answer};
                const std::vector<fs::path> paths = LIB::FilesOf(skin);
                back.moved = true;
                bool failed = false, kept = false;
                for (const fs::path& p : paths) {
                    const Deleted gone = DeleteSkinFile(p, skin);
                    failed = failed || gone == Deleted::Failed;
                    kept = kept || gone == Deleted::Kept;
                }
                back.out.end = failed ? End::CannotWrite : kept || paths.empty() ? End::CannotRead : End::Made;
                UE_LOGI("skin_import: a remove of %zu file(s): %s", paths.size(), EndWord(back.out.end));
            });
        },
        std::move(done));
}

void RemoveFile(const std::string& leaf, DoneFn done) {
    Take(
        [leaf](DoneFn answer) {
            W::Post(W::Queue::Make, [leaf, answer = std::move(answer)] {
                Back back{{}, answer};
                back.out.file = leaf;
                LIB::FileMark mark;
                if (!LIB::RefusedFile(leaf, mark)) {
                    back.out.end = End::CannotRead;
                } else {
                    back.moved = true;
                    const Deleted gone = DeleteJudged(mark.path, [&mark](HANDLE, DWORD&) {  // refused, and unchanged
                        std::error_code size, time;
                        const bool same = fs::file_size(mark.path, size) == mark.size && !size &&
                                          fs::last_write_time(mark.path, time) == mark.time && !time;
                        return same ? Judged::Same : Judged::Other;
                    });
                    back.out.end = gone == Deleted::Yes      ? End::Made
                                   : gone == Deleted::Failed ? End::CannotWrite
                                                             : End::CannotRead;
                }
                UE_LOGI("skin_import: a refused file: %s", EndWord(back.out.end));
            });
        },
        std::move(done));
}

std::string TitleOfModel(const fs::path& mdl) { return CV::CleanTitle(coop::text::ToUtf8(mdl.stem().wstring())); }

}  // namespace coop::skin_import
