// coop/dev/report_zip.cpp -- see coop/dev/report_zip.h.

#include "report_zip.h"

#include "miniz.h"

#include <cstdio>

namespace coop::dev::report_zip {
namespace {

bool ReadWhole(const std::wstring& path, std::string& out) {
    FILE* f = nullptr;
    if (::_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
    bool ok = std::fseek(f, 0, SEEK_END) == 0;
    const long size = ok ? std::ftell(f) : -1;
    ok = ok && size >= 0 && std::fseek(f, 0, SEEK_SET) == 0;
    if (ok) {
        out.resize(static_cast<size_t>(size));
        ok = std::fread(out.data(), 1, out.size(), f) == out.size();
    }
    std::fclose(f);
    return ok;
}

}  // namespace

bool Read(const std::wstring& path, std::vector<Item>& items, size_t& zipBytes, std::string& why) {
    std::string zip;
    if (!ReadWhole(path, zip)) {
        why = "the zip cannot be read";
        return false;
    }
    zipBytes = zip.size();
    mz_zip_archive z;
    mz_zip_zero_struct(&z);
    if (!mz_zip_reader_init_mem(&z, zip.data(), zip.size(), 0)) {
        why = "the zip does not open";
        return false;
    }
    const mz_uint count = mz_zip_reader_get_num_files(&z);
    for (mz_uint k = 0; k < count; ++k) {
        char name[260] = {};
        mz_zip_reader_get_filename(&z, k, name, sizeof(name));
        size_t size = 0;
        void* data = mz_zip_reader_extract_to_heap(&z, k, &size, 0);
        if (!data) {
            mz_zip_reader_end(&z);
            why = std::string(name) + " cannot be extracted";
            return false;
        }
        items.push_back({name, std::string(static_cast<const char*>(data), size)});
        mz_free(data);
    }
    mz_zip_reader_end(&z);
    return true;
}

const Item* Find(const std::vector<Item>& items, const char* name) {
    for (const Item& i : items)
        if (i.name == name) return &i;
    return nullptr;
}

}  // namespace coop::dev::report_zip
