#include <winsock2.h>
#include <ws2tcpip.h>

#include "elevated.h"
#include "hosts.h"
#include "privileged.h"

#include "shared/paths.h"
#include "shared/strings.h"
#include "shared/win_handle.h"

#include <bcrypt.h>

#include <algorithm>
#include <array>
#include <set>
#include <vector>

namespace mt::system {
namespace {

constexpr std::size_t hostsLimit = 7 * 1024 * 1024, copiesKept = 20;
constexpr std::string_view blank = " \t\r";

std::filesystem::path hostsFile() {
    wchar_t folder[MAX_PATH]{};
    if (const auto size = GetSystemDirectoryW(folder, MAX_PATH); !size || size >= MAX_PATH) failWindows("tools.error.failed");
    return std::filesystem::path(folder) / L"drivers" / L"etc" / L"hosts";
}

std::filesystem::path copiesFolder() { return dataDir() / L"backups" / L"hosts"; }

std::string readBytes(const std::filesystem::path& file) {
    FileReadStatus status{};
    auto bytes = readFile(file, nullptr, &status);
    if (!bytes && status != FileReadStatus::Missing) throw web::ToolError(status == FileReadStatus::TooLarge ? "tools.error.too_large" : "tools.error.io");
    return bytes.value_or("");
}

bool address(const std::string& text) {
    std::array<std::uint8_t, 16> bytes{};
    return InetPtonA(AF_INET, text.c_str(), bytes.data()) == 1 || InetPtonA(AF_INET6, text.c_str(), bytes.data()) == 1;
}

bool hostName(std::string_view name) {
    std::size_t part = 0;
    for (const char c : name) {
        if (c == '.') {
            if (!part) return false;
            part = 0;
        } else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') || ++part > 63) return false;
    }
    return part && name.size() <= 253;
}

bool lineFits(std::string_view line) {
    if (std::ranges::any_of(line, [](unsigned char c) { return (c < 32 && c != '\t' && c != '\r') || c == 127; })) return false;
    line = line.substr(0, line.find('#'));
    std::size_t words = 0;
    for (;;) {
        const auto start = line.find_first_not_of(blank);
        if (start == line.npos) return words != 1;
        line.remove_prefix(start);
        const auto word = line.substr(0, line.find_first_of(blank));
        if (words++ ? !hostName(word) : !address(std::string(word))) return false;
        line.remove_prefix(word.size());
    }
}

Json state() {
    const auto bytes = readBytes(hostsFile());
    Json::Array copies;
    for (const auto& copy : hostsCopies(copiesFolder())) copies.emplace_back(narrow(copy.filename().native()));
    return Json::Object{{"text", hostsText(bytes)}, {"digest", digestOf(bytes)}, {"copies", std::move(copies)}, {"folder", narrow(copiesFolder().native())}};
}

std::string_view withoutEnd(std::string_view line) {
    if (line.ends_with('\r')) line.remove_suffix(1);
    return line;
}

template<class Visit>
void eachLine(std::string_view text, Visit visit) {
    for (;;) {
        const auto end = text.find('\n');
        if (!visit(text.substr(0, end)) || end == text.npos) return;
        text.remove_prefix(end + 1);
    }
}

DWORD replaceStep(const std::filesystem::path& file, const std::filesystem::path& next, const std::filesystem::path& backup) {
    return ReplaceFileW(file.c_str(), next.c_str(), backup.c_str(), 0, nullptr, nullptr) ? ERROR_SUCCESS : GetLastError();
}

bool present(const std::filesystem::path& file) { return GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES; }

void checkText(const Json& input) {
    if (!input["text"].isString() || !input["digest"].isString()) throw web::ToolError("tools.error.input");
    if (input["text"].asString().size() > hostsLimit) throw web::ToolError("tools.error.too_large");
    if (const auto line = wrongHostsLine(input["text"].asString(), hostsText(readBytes(hostsFile())))) throw web::ToolError("hosts.line", std::to_string(*line));
}

}

std::string digestOf(std::string_view bytes) {
    std::array<std::uint8_t, 32> hash{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())), static_cast<ULONG>(bytes.size()), hash.data(), static_cast<ULONG>(hash.size())) < 0)
        throw web::ToolError("tools.error.failed", "SHA-256");
    std::string text;
    for (const auto byte : hash) {
        text += "0123456789abcdef"[byte >> 4];
        text += "0123456789abcdef"[byte & 15];
    }
    return text;
}

std::optional<std::size_t> wrongHostsLine(std::string_view text, std::string_view known) {
    std::set<std::string_view> old;
    eachLine(known, [&](std::string_view line) { return old.insert(withoutEnd(line)), true; });
    std::size_t number = 0;
    bool wrong = false;
    eachLine(text, [&](std::string_view line) {
        ++number;
        wrong = !lineFits(line) && !old.contains(withoutEnd(line));
        return !wrong;
    });
    return wrong ? std::optional(number) : std::nullopt;
}

std::string hostsText(std::string_view bytes) {
    if (bytes.starts_with("\xEF\xBB\xBF")) bytes.remove_prefix(3);
    if (utf8ToWide(bytes)) return std::string(bytes);
    std::wstring text(bytes.size(), L'\0');
    text.resize(static_cast<std::size_t>(MultiByteToWideChar(CP_ACP, 0, bytes.data(), static_cast<int>(bytes.size()), text.data(), static_cast<int>(text.size()))));
    return narrow(text);
}

void replaceHosts(const std::filesystem::path& file, std::string_view text, std::string_view digest, const ReplaceStep& replace) {
    if (digestOf(readBytes(file)) != digest) throw web::ToolError("hosts.changed");
    const auto attributes = GetFileAttributesW(file.c_str());
    const bool exists = attributes != INVALID_FILE_ATTRIBUTES;
    if (exists && (attributes & FILE_ATTRIBUTE_READONLY)) throw web::ToolError("hosts.read_only");
    auto next = file, backup = file;
    backup += L".mt-" + std::to_wstring(GetCurrentProcessId()) + L".bak";
    next += L".mt-" + std::to_wstring(GetCurrentProcessId());
    DWORD count = 0;
    bool written = false;
    {
        const WinHandle output(CreateFileW(next.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!output) failWindows("hosts.write");
        written = WriteFile(output.get(), text.data(), static_cast<DWORD>(text.size()), &count, nullptr) && count == text.size() && FlushFileBuffers(output.get());
    }
    DWORD code = written ? ERROR_SUCCESS : GetLastError();
    if (written && exists) code = (replace ? replace : ReplaceStep(replaceStep))(file, next, backup);
    else if (written && !MoveFileExW(next.c_str(), file.c_str(), MOVEFILE_WRITE_THROUGH)) code = GetLastError();
    if (written && code == ERROR_SUCCESS) {
        DeleteFileW(backup.c_str());
        return;
    }
    if (exists && !present(file) && !MoveFileExW(backup.c_str(), file.c_str(), MOVEFILE_WRITE_THROUGH) && !CopyFileW(backup.c_str(), file.c_str(), TRUE) &&
        !present(backup) && MoveFileExW(next.c_str(), file.c_str(), MOVEFILE_WRITE_THROUGH)) return;
    if (!exists || present(file)) DeleteFileW(next.c_str());
    failWindows("hosts.write", code);
}

std::vector<std::filesystem::path> hostsCopies(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> files;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
        const auto name = entry.path().filename().native();
        if (entry.is_regular_file(error) && name.starts_with(L"hosts-") && name.ends_with(L".txt")) files.push_back(entry.path());
    }
    std::ranges::sort(files, std::greater{});
    return files;
}

void keepHostsCopy(const std::filesystem::path& folder, std::string_view bytes, const SYSTEMTIME& time) {
    auto files = hostsCopies(folder);
    if (!files.empty() && readFile(files.front()) == bytes) return;
    wchar_t name[64];
    swprintf_s(name, L"hosts-%04u-%02u-%02u-%02u%02u%02u.txt", time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond);
    if (!writeFileAtomic(folder / name, bytes)) throw web::ToolError("hosts.copy");
    files = hostsCopies(folder);
    std::error_code error;
    for (std::size_t i = copiesKept; i < files.size(); ++i) std::filesystem::remove(files[i], error);
}

Json writeHosts(const Json& input) {
    onlyFields(input, {"text", "digest"});
    checkText(input);
    replaceHosts(hostsFile(), input["text"].asString(), input["digest"].asString());
    return Json::Object{};
}

void addHosts(web::Module& module) {
    auto& operations = module.operations;
    operations["system.hosts.read"] = [](const Json&, web::Call&) { return state(); };
    operations["system.hosts.copy"] = [](const Json& input, web::Call&) -> Json {
        const auto name = textOf(input, "name", 64);
        for (const auto& copy : hostsCopies(copiesFolder())) if (copy.filename().native() == name) return Json::Object{{"text", hostsText(readBytes(copy))}};
        throw web::ToolError("tools.error.path");
    };
    operations["system.hosts.write"] = [](const Json& input, web::Call& call) {
        onlyFields(input, {"text", "digest"});
        checkText(input);
        const auto bytes = readBytes(hostsFile());
        if (digestOf(bytes) != input["digest"].asString()) throw web::ToolError("hosts.changed");
        SYSTEMTIME time{};
        GetLocalTime(&time);
        keepHostsCopy(copiesFolder(), bytes, time);
        settle([&] { elevate(call.window, "system.hosts.write", input); }, [&] { return digestOf(readBytes(hostsFile())) == digestOf(input["text"].asString()); });
        return state();
    };
}

}
