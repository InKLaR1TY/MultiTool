#pragma once

#include "test.h"

#include <windows.h>
#include <objbase.h>

#include <filesystem>
#include <system_error>
#include <utility>

struct RegistryRoot {
    std::filesystem::path path;
    HKEY key = nullptr;

    RegistryRoot() {
        GUID guid{};
        wchar_t name[39]{};
        MT_EQ(CoCreateGuid(&guid), S_OK);
        MT_CHECK(StringFromGUID2(guid, name, static_cast<int>(std::size(name))));
        path = std::filesystem::absolute(std::wstring(L"MT8-") + name + L".hiv");
        const auto loaded = RegLoadAppKeyW(path.c_str(), &key, KEY_ALL_ACCESS, REG_PROCESS_APPKEY, 0);
        if (loaded != ERROR_SUCCESS) {
            close();
            throw std::system_error(static_cast<int>(loaded), std::system_category(), "RegLoadAppKeyW");
        }
    }

    void close() {
        if (key) RegCloseKey(std::exchange(key, nullptr));
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        std::filesystem::remove(path.native() + L".LOG1", ignored);
        std::filesystem::remove(path.native() + L".LOG2", ignored);
    }

    ~RegistryRoot() { close(); }
};
