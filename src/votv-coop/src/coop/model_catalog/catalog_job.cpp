// coop/model_catalog/catalog_job.cpp -- a model downloaded and made into a skin: the model's file brought (kept or from
// the site), laid into a work folder, given to coop/skin_import, and its textures file brought only when the importer
// says the model holds none. One job a model, the job's own until the process ends, whatever the screen does. The
// records are the game thread's; the files are brought on the catalog's main thread.

#include "coop/model_catalog/model_catalog.h"

#include "catalog_address.h"
#include "catalog_fetch.h"
#include "parts.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/catalog_cache/catalog_cache.h"
#include "coop/dev/catalog_red.h"
#include "ue_wrap/core/game_thread.h"
#include "ue_wrap/core/log.h"

#include <atomic>
#include <filesystem>
#include <map>
#include <utility>

namespace coop::model_catalog {
namespace {

namespace cache = coop::catalog_cache;
namespace SI = coop::skin_import;
using Refusal = coop::skin_convert::Refusal;

constexpr int kModelMs = 120000;
constexpr size_t kModelBytes = 32u << 20;

struct Record {
    Job job{Stage::None, Trouble::None, {}, false};
    fetch::Flag stop;    // the running try's; a job asked again takes a new one
};

std::map<std::string, Record> g_jobs;   // game thread

// What one try carries from thread to thread.
struct Try {
    std::string name;
    uint64_t date = 0;
    bool adult = false;
    fetch::Flag stop;
    std::wstring folder;    // the work folder, once made
    SI::Outcome first;      // the importer's answer without the textures file, once it gave one
    bool textured = false;  // the textures file lies beside the model
};

// The record of this try; null when the job was cancelled or asked again.
Record* Running(const Try& t) {
    const auto it = g_jobs.find(t.name);
    return it != g_jobs.end() && it->second.stop == t.stop && !t.stop->load() ? &it->second : nullptr;
}

// Game thread: the try is over. The work folder's two files go with it.
void End(const Try& t, Stage stage, Trouble trouble, const SI::Outcome& outcome) {
    cache::RemoveWorkFolder(t.folder);
    Record* const record = Running(t);
    if (!record) return;
    record->job.stage = stage;
    record->job.trouble = trouble;
    record->job.outcome = outcome;
    parts::NotifyChanged();
}

void Fail(Try t, Trouble trouble) {
    ue_wrap::game_thread::Post([t = std::move(t), trouble] { End(t, Stage::Failed, trouble, SI::Outcome{}); });
}

Trouble TroubleOf(fetch::Got got) {
    if (got == fetch::Got::Refused) return Trouble::Refused;
    return got == fetch::Got::NotThere ? Trouble::NotThere : Trouble::Net;
}

// The catalog's main thread: one of the model's two files, kept or from the site, into the work folder.
fetch::Got Lay(Try& t, cache::Kind kind, const wchar_t* leaf, bool& written) {
    written = false;
    const cache::Key key{t.name, t.date, kind};
    std::string bytes;
    if (!cache::Read(key, kModelBytes, bytes)) {
        fetch::Reply reply = fetch::Get(address::FileUrl(address::Base(), t.name, kind), {kModelMs, kModelBytes, false},
                                        std::string(), t.stop);
        if (reply.got != fetch::Got::Ok) return reply.got;
        bytes = std::move(reply.body);
        cache::Keep(key, bytes);
    }
    if (t.stop->load()) return fetch::Got::Stopped;
    if (t.folder.empty()) t.folder = cache::MakeWorkFolder();
    if (t.folder.empty()) return fetch::Got::Ok;
    const coop::atomic_file::Result result = coop::atomic_file::Write(
        std::filesystem::path(t.folder) / leaf, bytes, coop::atomic_file::Mode::Replace, coop::atomic_file::Sync::Cached);
    written = result.ok();
    if (!written) UE_LOGW("model_catalog: a model was not laid down: %s", coop::atomic_file::Describe(result).c_str());
    return fetch::Got::Ok;
}

void Convert(Try t);

// The catalog's main thread.
void BringTextures(Try t) {
    bool written = false;
    const fetch::Got got = Lay(t, cache::Kind::Textures, L"modelT.mdl", written);
    if (got == fetch::Got::Stopped) return cache::RemoveWorkFolder(t.folder);
    // A site with no textures file leaves the importer's answer as it stands: the model holds no pictures.
    if (got == fetch::Got::NotThere) {
        return ue_wrap::game_thread::Post([t = std::move(t)] { End(t, Stage::Done, Trouble::None, t.first); });
    }
    if (got != fetch::Got::Ok) return Fail(std::move(t), TroubleOf(got));
    if (!written) return Fail(std::move(t), Trouble::Disk);
    t.textured = true;
    ue_wrap::game_thread::Post([t = std::move(t)] { Convert(t); });
}

// Game thread: the importer's answer.
void Answered(Try t, const SI::Outcome& outcome) {
    Record* const record = Running(t);
    if (!record) return cache::RemoveWorkFolder(t.folder);
    if (outcome.end == SI::End::Refused && outcome.why == Refusal::NoTextures && !t.textured && !outcome.ofTextures) {
        t.first = outcome;
        record->job.stage = Stage::Downloading;
        parts::NotifyChanged();
        return fetch::Post(fetch::Line::Main, [t = std::move(t)] { BringTextures(t); });
    }
    // A file that is no model, or cut or overlong, is not worth keeping: the next press brings it anew.
    if (outcome.end == SI::End::Refused &&
        (outcome.why == Refusal::Head || outcome.why == Refusal::Size || outcome.why == Refusal::Broken)) {
        const cache::Key key{t.name, t.date, outcome.ofTextures ? cache::Kind::Textures : cache::Kind::Model};
        fetch::Post(fetch::Line::Main, [key] { cache::Drop(key); });
    }
    End(t, Stage::Done, Trouble::None, outcome);
}

// Game thread.
void Convert(Try t) {
    Record* const record = Running(t);
    if (!record) return cache::RemoveWorkFolder(t.folder);
    record->job.stage = Stage::Converting;
    parts::NotifyChanged();
    SI::Order order{std::filesystem::path(t.folder) / L"model.mdl", t.name, t.adult};
    SI::Import(std::move(order), [t = std::move(t)](const SI::Outcome& outcome) { Answered(t, outcome); });
}

// The catalog's main thread.
void BringModel(Try t) {
    bool written = false;
    const fetch::Got got = Lay(t, cache::Kind::Model, L"model.mdl", written);
    if (got == fetch::Got::Stopped) return cache::RemoveWorkFolder(t.folder);
    if (got != fetch::Got::Ok) return Fail(std::move(t), TroubleOf(got));
    if (!written) return Fail(std::move(t), Trouble::Disk);
    ue_wrap::game_thread::Post([t = std::move(t)] { Convert(t); });
}

}  // namespace

void Download(const std::string& name, bool wear) {
    address::ReadBase();
    Record& record = g_jobs[name];
    record.job.wear = wear;
    if (record.job.stage == Stage::Downloading || record.job.stage == Stage::Converting) return parts::NotifyChanged();
    record.job = Job{Stage::Downloading, Trouble::None, {}, wear};
    record.stop = std::make_shared<std::atomic<bool>>(false);
    const Entry* const entry = parts::FindEntry(name);
    if (!FolderThere() || !entry) {
        record.job.stage = Stage::Failed;
        record.job.trouble = !FolderThere() ? Trouble::NoFolder : Trouble::NotThere;
        return parts::NotifyChanged();
    }
    fetch::LiftHolds();
    const bool adult = entry->adult && !coop::dev::catalog_red::Is(coop::dev::catalog_red::Arm::NoAdult);
    Try t{name, entry->date, adult, record.stop, {}, {}, false};
    fetch::Post(fetch::Line::Main, [t = std::move(t)] { BringModel(t); });
    parts::NotifyChanged();
}

void Cancel(const std::string& name) {
    const auto it = g_jobs.find(name);
    if (it == g_jobs.end() || it->second.job.stage != Stage::Downloading) return;
    it->second.stop->store(true);
    it->second.job.stage = Stage::Cancelled;
    parts::NotifyChanged();
}

void parts::CancelJobs() {
    for (const auto& [name, record] : g_jobs) Cancel(name);
}

Job JobOf(const std::string& name) {
    const auto it = g_jobs.find(name);
    return it != g_jobs.end() ? it->second.job : Job{Stage::None, Trouble::None, {}, false};
}

}  // namespace coop::model_catalog
