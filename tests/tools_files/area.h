#pragma once

#include "common.h"
#include "shared/paths.h"
#include "test.h"

#include <filesystem>

namespace mt::files { web::Module module(); }

using namespace mt;
using namespace mt::files;

class Area {
public:
    Area();
    ~Area();
    std::wstring path(std::wstring_view name = {}) const;
    std::string text(std::wstring_view name = {}) const { return narrow(path(name)); }
    std::wstring write(std::wstring_view name, std::string_view content = "x") const;
    std::string read(std::wstring_view name) const;
    std::wstring folder(std::wstring_view name) const;
    std::vector<std::wstring> names(std::wstring_view name = {}) const;
    std::vector<std::wstring> recycled;

private:
    std::filesystem::path root_, data_;
    Recycler before_;
};

Json run(std::string_view operation, const Json& input = Json::Object{}, std::stop_token stop = {});
void makeJunction(const std::wstring& link, const std::wstring& target);
void setAge(const std::wstring& path, int hours);
std::string refusal(std::string_view operation, const Json& input);
