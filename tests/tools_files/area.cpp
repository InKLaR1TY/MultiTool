#include "area.h"

#include <cstring>
#include <winioctl.h>

Area::Area() {
    wchar_t folder[MAX_PATH]{}, full[32768]{};
    GetTempPathW(MAX_PATH, folder);
    GetLongPathNameW(folder, full, 32768);
    root_ = std::filesystem::path(full) / (L"mt-files-test-" + wide(randomName()));
    data_ = std::filesystem::path(full) / (L"mt-files-data-" + wide(randomName()));
    std::filesystem::create_directories(extended(root_.native()));
    SetEnvironmentVariableW(L"MULTITOOL_DATA_DIR", data_.c_str());
    before_ = recycler();
    recycler() = [this](const std::vector<std::wstring>& paths, const web::Call&) {
        for (const auto& path : paths) {
            recycled.push_back(path);
            std::filesystem::remove_all(extended(path));
        }
        return Json::Array{};
    };
}

Area::~Area() {
    recycler() = before_;
    std::error_code error;
    std::filesystem::remove_all(extended(root_.native()), error);
    std::filesystem::remove_all(data_, error);
}

std::wstring Area::path(std::wstring_view name) const { return name.empty() ? root_.native() : joined(root_.native(), name); }

std::wstring Area::write(std::wstring_view name, std::string_view content) const {
    const auto target = path(name);
    std::filesystem::create_directories(extended(folderOf(target)));
    const WinHandle file(CreateFileW(extended(target).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr));
    MT_CHECK(file);
    DWORD written = 0;
    MT_CHECK(WriteFile(file.get(), content.data(), static_cast<DWORD>(content.size()), &written, nullptr) && written == content.size());
    return target;
}

std::string Area::read(std::wstring_view name) const {
    const auto file = openForReading(path(name));
    std::string text(static_cast<std::size_t>(sizeOf(file.get(), path(name))), '\0');
    readSome(file.get(), {reinterpret_cast<std::uint8_t*>(text.data()), text.size()}, path(name));
    return text;
}

std::wstring Area::folder(std::wstring_view name) const {
    std::filesystem::create_directories(extended(path(name)));
    return path(name);
}

std::vector<std::wstring> Area::names(std::wstring_view name) const {
    std::vector<Entry> entries;
    MT_EQ(listFolder(path(name), entries), 0u);
    std::vector<std::wstring> result;
    for (const auto& entry : entries) result.push_back(entry.name);
    std::ranges::sort(result);
    return result;
}

Json run(std::string_view operation, const Json& input, std::stop_token stop) {
    static const auto operations = files::module();
    web::Call call{stop, [](const Json&) {}};
    return operations.operations.at(std::string(operation))(input, call);
}

std::string refusal(std::string_view operation, const Json& input) {
    try { run(operation, input); } catch (const web::ToolError& error) { return error.key; }
    return {};
}

void makeJunction(const std::wstring& link, const std::wstring& target) {
    std::filesystem::create_directories(link);
    WinHandle folder(CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    const auto name = L"\\??\\" + target;
    struct Header { DWORD tag; WORD length, reserved, nameOffset, nameLength, printOffset, printLength; };
    std::vector<std::uint8_t> data(sizeof(Header) + (name.size() + 2) * 2);
    auto& header = *reinterpret_cast<Header*>(data.data());
    header = {IO_REPARSE_TAG_MOUNT_POINT, static_cast<WORD>(data.size() - 8), 0, 0, static_cast<WORD>(name.size() * 2), static_cast<WORD>(name.size() * 2 + 2), 0};
    std::memcpy(data.data() + sizeof(Header), name.c_str(), name.size() * 2);
    DWORD done = 0;
    MT_CHECK(DeviceIoControl(folder.get(), FSCTL_SET_REPARSE_POINT, data.data(), static_cast<DWORD>(data.size()), nullptr, 0, &done, nullptr));
}

void setAge(const std::wstring& path, int hours) {
    const WinHandle file(CreateFileW(extended(path).c_str(), FILE_WRITE_ATTRIBUTES, 7, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    const auto time = filetime(nowTicks() - hours * 36000000000LL);
    MT_CHECK(SetFileTime(file.get(), &time, nullptr, &time));
}
