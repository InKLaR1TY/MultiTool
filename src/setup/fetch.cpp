#include "fetch.h"

#include "archive/archive.h"
#include "digest.h"
#include "shared/strings.h"

#include <windows.h>
#include <winhttp.h>

namespace mt::setup {
namespace {

struct Handle {
    HINTERNET value = nullptr;
    ~Handle() { if (value) WinHttpCloseHandle(value); }
};

[[noreturn]] void failNetwork(std::string_view step) {
    throw Failure{"setup.error.network", std::string(step) + " (" + std::to_string(GetLastError()) + ")"};
}

template<class Value>
Value need(formats::Result<Value> result) {
    if (!result) throw Failure{result.error().key, result.error().detail, result.cancelled()};
    if constexpr (!std::is_void_v<Value>) return std::move(*result);
}

}

void fetch(const Download& download, const std::filesystem::path& target, std::stop_token stop, const Bytes& progress) {
    const auto address = utf8ToWide(download.url).value_or(L"");
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (address.empty() || !WinHttpCrackUrl(address.c_str(), 0, 0, &parts)) failNetwork("url");
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    const std::wstring path = std::wstring(parts.lpszUrlPath, parts.dwUrlPathLength) + std::wstring(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    if (!secure && host != L"127.0.0.1") throw Failure{"setup.error.network", "https"};
    Handle session{WinHttpOpen(L"MultiTool-Setup", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)};
    if (!session.value) failNetwork("open");
    WinHttpSetTimeouts(session.value, 15000, 15000, 30000, 30000);
    Handle connection{WinHttpConnect(session.value, host.c_str(), parts.nPort, 0)};
    if (!connection.value) failNetwork("connect");
    Handle request{WinHttpOpenRequest(connection.value, L"GET", path.c_str(), nullptr, nullptr, nullptr, secure ? WINHTTP_FLAG_SECURE : 0)};
    if (!request.value) failNetwork("request");
    if (!WinHttpSendRequest(request.value, nullptr, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(request.value, nullptr)) failNetwork("send");
    DWORD status = 0, size = sizeof(status);
    WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &size, nullptr);
    if (status != 200) throw Failure{"setup.error.network", "HTTP " + std::to_string(status)};
    const auto output = need(formats::OutputFile::create(target));
    Digest digest;
    std::vector<std::uint8_t> buffer(1 << 17);
    std::uint64_t total = 0;
    for (;;) {
        if (stop.stop_requested()) throw Failure{{}, {}, true};
        DWORD count = 0;
        if (!WinHttpReadData(request.value, buffer.data(), static_cast<DWORD>(buffer.size()), &count)) failNetwork("read");
        if (!count) break;
        total += count;
        if (total > download.size) throw Failure{"setup.error.checksum", download.url};
        if (!digest.add({buffer.data(), count})) throw Failure{"setup.error.checksum", download.url};
        need(output->write({buffer.data(), count}));
        if (progress) progress(count);
    }
    if (total != download.size || digest.finish() != download.sha256) throw Failure{"setup.error.checksum", download.url};
    need(output->commit());
}

std::filesystem::path unpackEngine(const EngineInfo& info, const std::filesystem::path& archive, const std::filesystem::path& folder,
    const std::filesystem::path& sevenZip, std::stop_token stop) {
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (info.archive == "none") {
        std::filesystem::rename(archive, folder / info.file, error);
        if (error) throw Failure{"setup.error.write", info.id};
        return folder;
    }
    archive::Options options;
    options.sevenZip = sevenZip;
    options.stop = stop;
    if (info.archive == "zip") options.format = archive::Format::Zip;
    else if (info.archive == "7z") options.format = archive::Format::SevenZip;
    else if (info.archive == "tgz") options.format = archive::Format::Gzip;
    need(archive::extractArchive(archive, folder, options));
    if (std::filesystem::is_regular_file(folder / info.file, error)) return folder;
    for (const auto& entry : std::filesystem::directory_iterator(folder))
        if (entry.is_directory() && std::filesystem::is_regular_file(entry.path() / info.file, error)) return entry.path();
    throw Failure{"setup.error.engine", info.name};
}

std::uint64_t engineDownloadSize(const std::string& id, bool sevenZipReady) {
    const auto* info = findEngineInfo(id);
    if (!info || !info->sizeBytes || info->url.empty() || info->sha256.empty()) return 0;
    const auto* helper = findEngineInfo("7zr");
    return *info->sizeBytes + (info->archive == "7z" && !sevenZipReady && helper && helper->sizeBytes ? *helper->sizeBytes : 0);
}

void fetchEngine(const EngineInfo& info, const std::filesystem::path& folder, const std::filesystem::path& work,
    const std::filesystem::path& sevenZip, std::stop_token stop, const Bytes& progress) {
    if (info.url.empty() || info.sha256.empty() || !info.sizeBytes) throw Failure{"setup.error.engine", info.name};
    std::error_code error;
    std::filesystem::create_directories(work, error);
    auto unpacker = sevenZip;
    if (info.archive == "7z" && unpacker.empty()) {
        const auto* helper = findEngineInfo("7zr");
        if (!helper) throw Failure{"setup.error.engine", info.name};
        unpacker = work / helper->file;
        if (!std::filesystem::exists(unpacker, error)) fetch({helper->url, helper->sha256, *helper->sizeBytes}, unpacker, stop, progress);
    }
    const auto archive = work / (utf8ToWide(info.id).value_or(L"engine") + (info.archive == "7z" ? L".7z" : info.archive == "tgz" ? L".tgz" : L".zip"));
    fetch({info.url, info.sha256, *info.sizeBytes}, archive, stop, progress);
    const auto unpacked = unpackEngine(info, archive, work / (utf8ToWide(info.id).value_or(L"engine") + L".files"), unpacker, stop);
    std::filesystem::create_directories(folder.parent_path(), error);
    std::filesystem::rename(unpacked, folder, error);
    if (error) throw Failure{"setup.error.write", info.name};
    std::filesystem::remove(archive, error);
}

}
