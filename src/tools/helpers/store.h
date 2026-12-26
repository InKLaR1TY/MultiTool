#pragma once

#include "shared/win_handle.h"
#include "web/module.h"

#include <chrono>
#include <filesystem>
#include <vector>

namespace mt::helpers {

class Lock {
public:
    explicit Lock(std::wstring_view name);
    ~Lock();
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

private:
    WinHandle mutex_;
};

class Store {
public:
    Store(std::wstring_view file, std::string_view list);

    Json::Array& items() { return root[list_].asArray(); }
    Json* find(std::string_view id);
    void save() const;
    const std::string& damaged() const;
    void forgive();

    Json root;
    bool fresh = false;

private:
    Lock lock_;
    std::filesystem::path file_;
    std::string list_;
};

std::int64_t unixNow();
std::string newId();
std::string stamp(std::string_view text);
std::wstring wide(std::string_view text);
std::string narrow(std::wstring_view text);
const std::string& textField(const Json& input, std::string_view name, std::size_t limit);
std::filesystem::path chosenPath(const Json& input, std::string_view name = "path");
void writeFile(const std::filesystem::path& file, std::string_view bytes);
std::string windowsLines(std::string_view text);

}
