#pragma once

#include "common.h"

#include <restartmanager.h>

namespace mt::files {

struct Holder {
    DWORD id = 0;
    std::int64_t started = 0;
    std::wstring name;
    std::vector<std::wstring> files;
};

struct Places {
    std::vector<std::wstring> files, folders;
    bool cut = false;

    std::size_t size() const { return files.size() + folders.size(); }
};

bool& directSearch();
std::vector<Holder> holdersOf(const std::vector<std::wstring>& files);
Places placesOf(const std::vector<std::wstring>& paths, std::size_t limit, Skipped& skipped, const web::Call& call);
struct Held {
    std::vector<Holder> holders;
    bool partial = false;
};
bool mapsFile(DWORD process, const std::wstring& path);
Held heldBy(const Places& places, const web::Call& call);

}
