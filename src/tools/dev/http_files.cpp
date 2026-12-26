#include "http_files.h"
#include "strings.h"
#include "web/module.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>

namespace mt::dev {
namespace {

std::string_view trim(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
    return text;
}

bool token(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](unsigned char letter) {
        return letter > 32 && letter < 127 && std::string_view("()<>@,;:\\\"/[]?={}").find(static_cast<char>(letter)) == std::string_view::npos;
    });
}

int digit(char letter) {
    if (letter >= '0' && letter <= '9') return letter - '0';
    letter |= 32;
    return letter >= 'a' && letter <= 'f' ? letter - 'a' + 10 : -1;
}

std::optional<std::string> percentDecoded(std::string_view text) {
    std::string result;
    for (std::size_t at = 0; at < text.size(); ++at) {
        if (text[at] != '%') { result += text[at]; continue; }
        if (at + 2 >= text.size()) return std::nullopt;
        const int high = digit(text[at + 1]), low = digit(text[at + 2]);
        if (high < 0 || low < 0) return std::nullopt;
        result += static_cast<char>(high * 16 + low);
        at += 2;
    }
    return result;
}

bool number(std::string_view text, std::uint64_t& value) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc() && end == text.data() + text.size() && !text.empty();
}

std::wstring finalName(HANDLE file) {
    std::wstring text(32768, L'\0');
    const auto size = GetFinalPathNameByHandleW(file, text.data(), static_cast<DWORD>(text.size()), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    text.resize(size < text.size() ? size : 0);
    return text;
}

bool hidden(DWORD attributes) { return attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM); }

std::string html(std::string_view text) {
    std::string result;
    for (const char letter : text) {
        if (letter == '&') result += "&amp;";
        else if (letter == '<') result += "&lt;";
        else if (letter == '>') result += "&gt;";
        else if (letter == '"') result += "&quot;";
        else result += letter;
    }
    return result;
}

std::string size(std::uint64_t bytes) {
    constexpr std::array units{"B", "KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes);
    std::size_t unit = 0;
    while (value >= 1024 && unit + 1 < units.size()) { value /= 1024; ++unit; }
    return unit ? std::format("{:.1f} {}", value, units[unit]) : std::format("{} B", bytes);
}

std::uint64_t join(DWORD high, DWORD low) { return static_cast<std::uint64_t>(high) << 32 | low; }

}

std::string_view HttpRequest::header(std::string_view name) const {
    const auto found = headers.find(name);
    return found == headers.end() ? std::string_view() : found->second;
}

std::optional<HttpRequest> readRequest(std::string_view head) {
    HttpRequest request;
    bool first = true;
    while (!head.empty()) {
        const auto end = head.find("\r\n");
        if (end == head.npos) return std::nullopt;
        const auto line = head.substr(0, end);
        head.remove_prefix(end + 2);
        if (std::ranges::any_of(line, [](char letter) { return letter == '\r' || letter == '\n' || letter == '\0'; })) return std::nullopt;
        if (first) {
            const auto space = line.find(' '), last = line.rfind(' ');
            if (space == line.npos || last == space) return std::nullopt;
            const auto version = line.substr(last + 1);
            if (version != "HTTP/1.1" && version != "HTTP/1.0") return std::nullopt;
            request.method = line.substr(0, space);
            request.target = line.substr(space + 1, last - space - 1);
            request.minor = version.back() - '0';
            if (!token(request.method) || request.target.empty() || request.target.find(' ') != std::string::npos) return std::nullopt;
            first = false;
            continue;
        }
        if (line.empty()) break;
        const auto colon = line.find(':');
        if (colon == line.npos || !token(line.substr(0, colon))) return std::nullopt;
        const auto [position, added] = request.headers.try_emplace(asciiLower(line.substr(0, colon)), trim(line.substr(colon + 1)));
        if (!added && position->first == "host") return std::nullopt;
    }
    if (first || (request.minor == 1 && !request.headers.contains("host"))) return std::nullopt;
    return request;
}

bool servableName(std::wstring_view name) {
    if (name.empty() || name.size() > 255 || name.back() == L' ' || name.back() == L'.') return false;
    if (name.front() == L'.' && name != L".well-known") return false;
    if (std::ranges::any_of(name, [](wchar_t letter) { return letter < 32 || std::wstring_view(L"<>:\"/\\|?*").find(letter) != std::wstring_view::npos; })) return false;
    auto stem = name.substr(0, name.find(L'.'));
    while (!stem.empty() && stem.back() == L' ') stem.remove_suffix(1);
    for (const auto* device : {L"CON", L"PRN", L"AUX", L"NUL", L"CONIN$", L"CONOUT$"}) if (equalsIgnoreCase(stem, device)) return false;
    if (stem.size() == 4 && (equalsIgnoreCase(stem.substr(0, 3), L"COM") || equalsIgnoreCase(stem.substr(0, 3), L"LPT")))
        return std::wstring_view(L"0123456789\u00B9\u00B2\u00B3").find(stem[3]) == std::wstring_view::npos;
    return true;
}

std::optional<std::vector<std::wstring>> pathParts(std::string_view target) {
    target = target.substr(0, target.find_first_of("?#"));
    if (!target.starts_with('/')) return std::nullopt;
    const auto decoded = percentDecoded(target);
    if (!decoded) return std::nullopt;
    const auto path = utf8ToWide(*decoded);
    if (!path) return std::nullopt;
    std::vector<std::wstring> parts;
    std::wstring_view rest(*path);
    rest.remove_prefix(1);
    while (!rest.empty()) {
        const auto end = rest.find(L'/');
        const auto part = rest.substr(0, end);
        if (!servableName(part) || parts.size() >= 64) return std::nullopt;
        parts.emplace_back(part);
        if (end == rest.npos) break;
        rest.remove_prefix(end + 1);
    }
    return parts;
}

RangeKind readRange(std::string_view header, std::uint64_t size, ByteRange& range) {
    if (!asciiLower(header.substr(0, 6)).starts_with("bytes=")) return RangeKind::Whole;
    header = trim(header.substr(6));
    const auto dash = header.find('-');
    if (dash == header.npos || header.find(',') != header.npos) return RangeKind::Whole;
    const auto from = trim(header.substr(0, dash)), to = trim(header.substr(dash + 1));
    std::uint64_t first = 0, last = 0;
    if (from.empty()) {
        if (!number(to, last)) return RangeKind::Whole;
        if (!last || !size) return RangeKind::Wrong;
        range = {size - std::min(last, size), size - 1};
        return RangeKind::Part;
    }
    if (!number(from, first) || (!to.empty() && !number(to, last)) || (!to.empty() && last < first)) return RangeKind::Whole;
    if (first >= size) return RangeKind::Wrong;
    range = {first, to.empty() ? size - 1 : std::min(last, size - 1)};
    return RangeKind::Part;
}

std::string_view mimeType(const std::filesystem::path& file) {
    static const std::map<std::string_view, std::string_view> types{
        {".html", "text/html"}, {".htm", "text/html"}, {".css", "text/css"}, {".js", "text/javascript"}, {".mjs", "text/javascript"}, {".json", "application/json"}, {".map", "application/json"},
        {".webmanifest", "application/manifest+json"}, {".xml", "application/xml"}, {".txt", "text/plain"}, {".log", "text/plain"}, {".md", "text/markdown"}, {".csv", "text/csv"}, {".ics", "text/calendar"}, {".vtt", "text/vtt"},
        {".svg", "image/svg+xml"}, {".png", "image/png"}, {".jpg", "image/jpeg"}, {".jpeg", "image/jpeg"}, {".gif", "image/gif"}, {".webp", "image/webp"}, {".avif", "image/avif"}, {".bmp", "image/bmp"}, {".ico", "image/x-icon"}, {".tif", "image/tiff"}, {".tiff", "image/tiff"},
        {".mp4", "video/mp4"}, {".m4v", "video/mp4"}, {".webm", "video/webm"}, {".mov", "video/quicktime"}, {".mkv", "video/x-matroska"}, {".avi", "video/x-msvideo"}, {".ogv", "video/ogg"},
        {".mp3", "audio/mpeg"}, {".m4a", "audio/mp4"}, {".aac", "audio/aac"}, {".ogg", "audio/ogg"}, {".opus", "audio/ogg"}, {".wav", "audio/wav"}, {".flac", "audio/flac"}, {".weba", "audio/webm"},
        {".woff", "font/woff"}, {".woff2", "font/woff2"}, {".ttf", "font/ttf"}, {".otf", "font/otf"}, {".wasm", "application/wasm"}, {".pdf", "application/pdf"}, {".zip", "application/zip"}, {".gz", "application/gzip"}, {".7z", "application/x-7z-compressed"},
        {".rar", "application/vnd.rar"}, {".tar", "application/x-tar"}, {".epub", "application/epub+zip"}, {".rtf", "application/rtf"}, {".doc", "application/msword"}, {".xls", "application/vnd.ms-excel"}, {".ppt", "application/vnd.ms-powerpoint"},
        {".docx", "application/vnd.openxmlformats-officedocument.wordprocessingml.document"}, {".xlsx", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"}, {".pptx", "application/vnd.openxmlformats-officedocument.presentationml.presentation"}
    };
    const auto found = types.find(asciiLower(wideToUtf8(file.extension().native()).value_or("")));
    return found == types.end() ? "application/octet-stream" : found->second;
}

std::string encodePath(std::string_view text) {
    std::string result;
    for (const unsigned char letter : text) {
        const bool plain = (letter >= '0' && letter <= '9') || ((letter | 32) >= 'a' && (letter | 32) <= 'z' && letter < 128) || (letter && std::string_view("-._~/!$&'()*+,;=@").find(static_cast<char>(letter)) != std::string_view::npos);
        if (plain) result += static_cast<char>(letter);
        else result += std::format("%{:02X}", letter);
    }
    return result;
}

std::string httpDate(std::uint64_t fileTime) {
    const FILETIME time{static_cast<DWORD>(fileTime), static_cast<DWORD>(fileTime >> 32)};
    SYSTEMTIME parts{};
    if (!FileTimeToSystemTime(&time, &parts)) return {};
    constexpr std::array days{"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    constexpr std::array months{"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    return std::format("{}, {:02} {} {:04} {:02}:{:02}:{:02} GMT", days[parts.wDayOfWeek], parts.wDay, months[parts.wMonth - 1], parts.wYear, parts.wHour, parts.wMinute, parts.wSecond);
}

bool allowedHost(std::string_view host, bool lan, std::string_view computer) {
    std::string name = asciiLower(host);
    const auto colon = name.starts_with('[') ? name.find(':', name.find(']')) : name.find(':');
    if (colon != name.npos) {
        std::uint64_t port = 0;
        if (!number(std::string_view(name).substr(colon + 1), port)) return false;
        name.resize(colon);
    }
    if (name == "localhost" || name == "127.0.0.1" || name.ends_with(".localhost")) return true;
    if (!lan) return false;
    if (const auto own = asciiLower(computer); !own.empty() && (name == own || name == own + ".local")) return true;
    int dots = 0;
    for (std::string_view rest(name);;) {
        const auto end = rest.find('.');
        std::uint64_t part = 0;
        if (rest.substr(0, end).size() > 3 || !number(rest.substr(0, end), part) || part > 255) return false;
        if (end == rest.npos) return dots == 3;
        ++dots;
        rest.remove_prefix(end + 1);
    }
}

std::string listingPage(std::string_view path, std::vector<Entry> entries, bool root) {
    std::ranges::sort(entries, [](const Entry& left, const Entry& right) {
        if (left.folder != right.folder) return left.folder;
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE | SORT_DIGITSASNUMBERS, left.name.data(), static_cast<int>(left.name.size()), right.name.data(), static_cast<int>(right.name.size()), nullptr, nullptr, 0) == CSTR_LESS_THAN;
    });
    std::string page = "<!doctype html>\n<html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width\"><title>" + html(path) + "</title>"
        "<style>:root{color-scheme:light dark}body{font:15px/1.5 \"Segoe UI\",system-ui,sans-serif;margin:24px;overflow-wrap:anywhere}h1{font-size:20px}table{border-collapse:collapse}td{padding:3px 20px 3px 0}td+td{text-align:right;white-space:nowrap}</style></head><body><h1>"
        + html(path) + "</h1><table>\n";
    if (!root) page += "<tr><td><a href=\"../\">..</a></td><td></td></tr>\n";
    for (const auto& entry : entries) {
        const auto name = wideToUtf8(entry.name);
        if (!name) continue;
        const std::string tail = entry.folder ? "/" : "";
        page += "<tr><td><a href=\"./" + html(encodePath(*name)) + tail + "\">" + html(*name) + tail + "</a></td><td>" + (entry.folder ? "" : size(entry.size)) + "</td></tr>\n";
    }
    return page + "</table></body></html>\n";
}

Root::Root(const std::filesystem::path& folder) {
    if (!folder.is_absolute() || !folder.has_relative_path()) throw web::ToolError("error.folder");
    const FileHandle handle(CreateFileW(folder.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!handle || !GetFileInformationByHandle(handle.value, &info)) throw web::ToolError("tools.error.path");
    if (!(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) throw web::ToolError("tools.error.path");
    if (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT && !(info.dwFileAttributes & (FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_PINNED | FILE_ATTRIBUTE_UNPINNED))) throw web::ToolError("error.folder");
    final_ = finalName(handle.value);
    if (!final_.starts_with(L"\\\\?\\") || final_.starts_with(L"\\\\?\\UNC\\") || final_.size() <= 7) throw web::ToolError("error.folder");
    std::wstring windows(MAX_PATH, L'\0');
    windows.resize(GetWindowsDirectoryW(windows.data(), MAX_PATH));
    const auto inside = final_.substr(4) + L"\\";
    if (inside.size() > windows.size() && equalsIgnoreCase(std::wstring_view(inside).substr(0, windows.size() + 1), windows + L"\\")) throw web::ToolError("error.folder");
}

FileHandle Root::open(const std::vector<std::wstring>& parts, BY_HANDLE_FILE_INFORMATION& info) const {
    std::wstring path = final_;
    for (const auto& part : parts) {
        path += L'\\' + part;
        const auto attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || hidden(attributes)) return {};
    }
    FileHandle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    if (!file || GetFileType(file.value) != FILE_TYPE_DISK || !GetFileInformationByHandle(file.value, &info) || !equalsIgnoreCase(finalName(file.value), path)) return {};
    return file;
}

std::vector<Entry> Root::list(const FileHandle& folder, std::size_t limit) {
    std::vector<Entry> entries;
    alignas(FILE_ID_BOTH_DIR_INFO) std::array<std::byte, 65536> buffer;
    while (entries.size() < limit && GetFileInformationByHandleEx(folder.value, FileIdBothDirectoryInfo, buffer.data(), static_cast<DWORD>(buffer.size()))) {
        for (const auto* at = buffer.data();;) {
            const auto& item = *reinterpret_cast<const FILE_ID_BOTH_DIR_INFO*>(at);
            const std::wstring_view name(item.FileName, item.FileNameLength / sizeof(wchar_t));
            const bool link = item.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT && (item.EaSize == IO_REPARSE_TAG_SYMLINK || item.EaSize == IO_REPARSE_TAG_MOUNT_POINT);
            if (servableName(name) && !hidden(item.FileAttributes) && !link)
                entries.push_back({std::wstring(name), (item.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, join(item.EndOfFile.HighPart, item.EndOfFile.LowPart), join(item.LastWriteTime.HighPart, item.LastWriteTime.LowPart)});
            if (!item.NextEntryOffset || entries.size() >= limit) break;
            at += item.NextEntryOffset;
        }
    }
    return entries;
}

}
