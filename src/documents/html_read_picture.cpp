#include "html_read_picture.h"

#include "formats/safe_folder.h"
#include "shared/win_handle.h"

#include <windows.h>

namespace mt::documents::docx_text_detail {
namespace {

constexpr auto blocked = "notice.documents.external_picture";
constexpr auto broken = "notice.documents.broken_picture";
constexpr auto large = "notice.documents.large_picture";

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

char urlByte(std::string_view source, std::size_t& at) {
    const auto c = source[at++];
    if (c != '%') return c;
    if (source.size() - at < 2) throw Notice{broken, {}};
    const int high = hexDigit(source[at]), low = hexDigit(source[at + 1]);
    if (high < 0 || low < 0) throw Notice{broken, {}};
    at += 2;
    return static_cast<char>(high * 16 + low);
}

int base64Digit(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

formats::Bytes dataPicture(std::string_view source, std::uint64_t maxBytes, std::stop_token stop) {
    const auto comma = source.substr(0, 256).find(',');
    if (comma == source.npos) throw Notice{broken, {}};
    const auto header = asciiLower(source.substr(5, comma - 5));
    if (!header.starts_with("image/")) throw Notice{broken, {}};
    source.remove_prefix(comma + 1);
    const bool encoded = header.ends_with(";base64");
    formats::Bytes bytes;
    std::uint32_t bits = 0;
    int count = 0, padding = 0;
    std::size_t checked = 0;
    for (std::size_t at = 0; at < source.size();) {
        if (at >= checked) { checkStop(stop); checked = at + 65536; }
        const char c = urlByte(source, at);
        if (encoded) {
            if (space(c)) continue;
            if (c == '=') {
                if (++padding > 2) throw Notice{broken, {}};
                continue;
            }
            const int digit = base64Digit(c);
            if (digit < 0 || padding) throw Notice{broken, {}};
            bits = (bits << 6) | static_cast<std::uint32_t>(digit);
            count += 6;
            if (count < 8) continue;
            count -= 8;
        }
        if (bytes.size() >= maxBytes) throw Notice{large, {}};
        bytes.push_back(static_cast<std::uint8_t>(encoded ? bits >> count : static_cast<unsigned char>(c)));
    }
    if (encoded && (count == 6 || (padding && count != padding * 2) || (bits & ((1u << count) - 1)))) throw Notice{broken, {}};
    return bytes;
}

WinHandle openLocal(const std::filesystem::path& path, bool directory) {
    const auto mode = directory ? FILE_FLAG_BACKUP_SEMANTICS : FILE_FLAG_SEQUENTIAL_SCAN;
    WinHandle handle(CreateFileW(formats::longPath(path).c_str(), directory ? FILE_READ_ATTRIBUTES : GENERIC_READ,
        FILE_SHARE_READ, nullptr, OPEN_EXISTING, mode | FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_OPEN_NO_RECALL, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (!handle || !GetFileInformationByHandle(handle.get(), &info)) throw Notice{broken, {}};
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) || (info.dwFileAttributes & FILE_ATTRIBUTE_DEVICE) ||
        ((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != directory ||
        (!directory && (GetFileType(handle.get()) != FILE_TYPE_DISK || info.nNumberOfLinks != 1))) throw Notice{blocked, {}};
    return handle;
}

formats::Bytes diskPicture(const std::filesystem::path& folder, std::string_view address, std::uint64_t maxBytes, std::stop_token stop) {
    if (folder.empty() || address.empty() || address.size() > 4096 || address.find('\\') != address.npos) throw Notice{blocked, {}};
    std::string name;
    try {
        for (std::size_t at = 0; at < address.size();) name += urlByte(address, at);
    } catch (const Notice&) {
        throw Notice{blocked, {}};
    }
    if (name.find_first_of("\\:?#") != name.npos) throw Notice{blocked, {}};
    const auto relative = formats::safeRelativeName(name);
    if (!relative || relative->changed || relative->parts.size() > 16) throw Notice{blocked, {}};
    const auto root = folder.root_path();
    const auto drive = root.native();
    if (drive.size() != 3 || drive[1] != L':' || drive[2] != L'\\') throw Notice{blocked, {}};
    const auto type = GetDriveTypeW(root.c_str());
    if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE && type != DRIVE_CDROM && type != DRIVE_RAMDISK) throw Notice{blocked, {}};
    auto path = root;
    std::vector<WinHandle> pinned;
    for (const auto& part : folder.relative_path()) {
        checkStop(stop);
        if (pinned.size() >= 64 || part.native().find(L':') != std::wstring::npos) throw Notice{blocked, {}};
        if (part.empty()) continue;
        path /= part;
        pinned.push_back(openLocal(path, true));
    }
    for (std::size_t at = 0; at + 1 < relative->parts.size(); ++at) {
        checkStop(stop);
        path /= relative->parts[at];
        pinned.push_back(openLocal(path, true));
    }
    const auto file = openLocal(path / relative->parts.back(), false);
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.get(), &size) || size.QuadPart < 0) throw Notice{broken, {}};
    if (static_cast<std::uint64_t>(size.QuadPart) > maxBytes) throw Notice{large, {}};
    formats::Bytes bytes(static_cast<std::size_t>(size.QuadPart));
    for (std::size_t at = 0; at < bytes.size();) {
        checkStop(stop);
        const auto length = static_cast<DWORD>(std::min<std::size_t>(bytes.size() - at, 65536));
        DWORD read = 0;
        if (!ReadFile(file.get(), bytes.data() + at, length, &read, nullptr) || read == 0) throw Notice{broken, {}};
        at += read;
    }
    return bytes;
}

}

std::string detectedPictureType(formats::ByteView bytes) {
    const auto prefix = formats::asText(bytes);
    if ((prefix.starts_with("RIFF") && prefix.size() < 12) ||
        (prefix.starts_with(std::string_view("\1\0\0\0", 4)) && prefix.size() < 44)) return {};
    return pictureType(bytes);
}

std::optional<std::size_t> HtmlPictures::add(std::string_view source) {
    source = trim(source);
    if (source.empty()) return {};
    const bool data = asciiLower(source.substr(0, 5)) == "data:";
    if (!data && source.size() <= 4096) {
        if (const auto found = paths_.find(source); found != paths_.end()) return found->second;
        if (paths_.size() < maxPictures) return paths_.emplace(std::string(source), load(source, false)).first->second;
    }
    return load(source, data);
}

std::optional<std::size_t> HtmlPictures::load(std::string_view source, bool data) {
    try {
        if (document_.pictures.size() >= maxPictures || (!data && paths_.size() >= maxPictures)) throw Notice{large, {}};
        const auto maxBytes = std::min({options_.maxPictureBytes, options_.maxPicturesBytes - bytes_, std::uint64_t{128} << 20});
        auto bytes = data ? dataPicture(source, maxBytes, options_.stop) : diskPicture(folder_, source, maxBytes, options_.stop);
        auto type = detectedPictureType(bytes);
        if (type.empty()) throw Notice{broken, {}};
        bytes_ += bytes.size();
        document_.pictures.push_back({{}, std::move(type), std::move(bytes)});
        return document_.pictures.size() - 1;
    } catch (const Notice& notice) {
        document_.notice(notice.key);
        return {};
    }
}

}
