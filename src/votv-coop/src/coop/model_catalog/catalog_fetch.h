// coop/model_catalog/catalog_fetch.h -- the catalog's four threads and its one way of asking the site: one thread takes
// the lists and the models, three take pictures. A refusal (403, 429) or three transport failures in a row hold every
// further request back. Private to coop/model_catalog.

#pragma once

#include "catalog_address.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace coop::model_catalog::fetch {

enum class Line : uint8_t { Main, Pictures };
using Flag = std::shared_ptr<std::atomic<bool>>;   // raised: the request it was given to ends

// `job` runs on a thread of `line`; `first` puts it ahead of those waiting. Nothing once stopped. Any thread.
void Post(Line line, std::function<void()> job, bool first = false);
void Stop();       // every request's flag is raised and no job starts any more; no thread is joined
bool Stopping();

enum class Got : uint8_t { Ok, NotModified, NotThere, Refused, Failed, TooBig, Stopped };
struct Limits {
    int totalMs;
    size_t cap;
    bool unpack;
};
struct Reply {
    Got got = Got::Failed;
    std::string body;   // with Ok: the whole body of a 200
    std::string etag;
};
// One GET. `etag` empty: none is sent, and a 304 is then a failure. `stop` may be null. A catalog thread only.
Reply Get(const address::Url& url, const Limits& limits, const std::string& etag, const Flag& stop);

// The tab is opened, or a download is pressed: a hold of transport failures ends, a refusal's ends once it is ten minutes old.
void LiftHolds();
bool Refusing();   // a 403 or 429 holds

}  // namespace coop::model_catalog::fetch
