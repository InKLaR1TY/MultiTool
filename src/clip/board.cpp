#include "board.h"

#include "screen/image.h"
#include "shared/process_launch.h"
#include "shared/strings.h"

#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstring>

namespace mt::clip {
namespace {

constexpr std::size_t textLimit = 20 * 1024 * 1024;
constexpr std::size_t imageLimit = 400 * 1024 * 1024;

struct Formats {
    UINT exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    UINT history = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    UINT ignore = RegisterClipboardFormatW(L"Clipboard Viewer Ignore");
    UINT html = RegisterClipboardFormatW(L"HTML Format");
    UINT rtf = RegisterClipboardFormatW(L"Rich Text Format");
    UINT png = RegisterClipboardFormatW(L"PNG");
    UINT own = RegisterClipboardFormatW(L"MultiTool.Clip.Item");
    UINT drop = RegisterClipboardFormatW(CFSTR_PREFERREDDROPEFFECT);
};

const Formats& formats() {
    static const Formats value;
    return value;
}

class Opened {
public:
    explicit Opened(HWND owner) {
        for (int attempt = 0; attempt < 40 && !open_; ++attempt) {
            open_ = OpenClipboard(owner) != FALSE;
            if (!open_) Sleep(25);
        }
    }
    ~Opened() { if (open_) CloseClipboard(); }
    explicit operator bool() const { return open_; }

private:
    bool open_ = false;
};

std::string bytes(UINT format, std::size_t limit) {
    const auto data = IsClipboardFormatAvailable(format) ? GetClipboardData(format) : nullptr;
    const auto size = data ? GlobalSize(data) : 0;
    if (!size || size > limit) return {};
    std::string result;
    if (const auto* source = static_cast<const char*>(GlobalLock(data))) {
        result.assign(source, size);
        GlobalUnlock(data);
    }
    return result;
}

std::string untilZero(std::string value) {
    if (const auto end = value.find('\0'); end != value.npos) value.resize(end);
    return value;
}

std::string text() {
    const auto raw = bytes(CF_UNICODETEXT, textLimit * 2);
    std::wstring value(raw.size() / sizeof(wchar_t), L'\0');
    std::memcpy(value.data(), raw.data(), value.size() * sizeof(wchar_t));
    if (const auto end = value.find(L'\0'); end != value.npos) value.resize(end);
    if (value.empty()) return {};
    const int length = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), result.data(), length, nullptr, nullptr);
    return result;
}

std::vector<std::string> files() {
    std::vector<std::string> result;
    const auto data = IsClipboardFormatAvailable(CF_HDROP) ? static_cast<HDROP>(GetClipboardData(CF_HDROP)) : nullptr;
    if (!data) return result;
    const UINT count = std::min(DragQueryFileW(data, UINT(-1), nullptr, 0), 2000u);
    for (UINT i = 0; i < count; ++i) {
        std::wstring path(DragQueryFileW(data, i, nullptr, 0) + 1, L'\0');
        path.resize(DragQueryFileW(data, i, path.data(), static_cast<UINT>(path.size())));
        if (const auto value = wideToUtf8(path); value && !value->empty()) result.push_back(*value);
    }
    return result;
}

std::string bitmapFile(const std::string& dib) {
    BITMAPINFOHEADER header{};
    if (dib.size() < sizeof(header)) return {};
    std::memcpy(&header, dib.data(), sizeof(header));
    if (header.biSize < sizeof(header) || header.biSize > dib.size()) return {};
    std::size_t offset = header.biSize;
    if (header.biBitCount <= 8) offset += std::size_t(header.biClrUsed ? header.biClrUsed : 1u << header.biBitCount) * 4;
    else {
        if (header.biCompression == BI_BITFIELDS && header.biSize == sizeof(header)) offset += 12;
        offset += std::size_t(header.biClrUsed) * 4;
    }
    if (offset >= dib.size()) return {};
    BITMAPFILEHEADER file{0x4D42, static_cast<DWORD>(sizeof(BITMAPFILEHEADER) + dib.size()), 0, 0, static_cast<DWORD>(sizeof(BITMAPFILEHEADER) + offset)};
    std::string result(reinterpret_cast<const char*>(&file), sizeof(file));
    return result + dib;
}

std::optional<screen::Image> decoded(const std::string& data) {
    const auto* first = reinterpret_cast<const std::byte*>(data.data());
    return data.empty() ? std::nullopt : screen::decode({first, first + data.size()});
}

std::string asText(const std::vector<std::byte>& data) { return {reinterpret_cast<const char*>(data.data()), data.size()}; }

std::string smaller(const screen::Image& image) {
    constexpr int width = 240, height = 120;
    const double ratio = std::min({1.0, double(width) / image.width, double(height) / image.height});
    screen::Image result(std::max(1, static_cast<int>(image.width * ratio)), std::max(1, static_cast<int>(image.height * ratio)));
    for (int y = 0; y < result.height; ++y) for (int x = 0; x < result.width; ++x) {
        const int left = static_cast<int>(std::int64_t(x) * image.width / result.width), right = std::max(left + 1, static_cast<int>(std::int64_t(x + 1) * image.width / result.width));
        const int top = static_cast<int>(std::int64_t(y) * image.height / result.height), bottom = std::max(top + 1, static_cast<int>(std::int64_t(y + 1) * image.height / result.height));
        const int stepX = std::max(1, (right - left) / 6), stepY = std::max(1, (bottom - top) / 6);
        std::uint32_t sum[4]{}, count = 0;
        for (int sy = top; sy < bottom; sy += stepY) for (int sx = left; sx < right; sx += stepX, ++count)
            for (int k = 0; k < 4; ++k) sum[k] += (image.at(sx, sy) >> (k * 8)) & 255;
        result.at(x, y) = sum[0] / count | (sum[1] / count) << 8 | (sum[2] / count) << 16 | (sum[3] / count) << 24;
    }
    return asText(screen::encode(result, "png"));
}

HGLOBAL memory(const void* data, std::size_t size, std::size_t extra = 0) {
    const auto result = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, size + extra);
    if (!result) return nullptr;
    if (auto* target = GlobalLock(result)) {
        std::memcpy(target, data, size);
        GlobalUnlock(result);
    }
    return result;
}

bool set(UINT format, HGLOBAL data) {
    if (data && SetClipboardData(format, data)) return true;
    if (data) GlobalFree(data);
    return false;
}

HGLOBAL dropFiles(const std::vector<std::string>& paths) {
    std::wstring list;
    for (const auto& path : paths) list += utf8ToWide(path).value_or(L"") + L'\0';
    list += L'\0';
    std::string data(sizeof(DROPFILES), '\0');
    DROPFILES header{sizeof(DROPFILES), {}, FALSE, TRUE};
    std::memcpy(data.data(), &header, sizeof(header));
    data.append(reinterpret_cast<const char*>(list.data()), list.size() * sizeof(wchar_t));
    return memory(data.data(), data.size());
}

HGLOBAL bitmap(const screen::Image& image) {
    BITMAPINFOHEADER header{sizeof(header), image.width, image.height, 1, 32, BI_RGB};
    std::string data(reinterpret_cast<const char*>(&header), sizeof(header));
    const auto row = static_cast<std::size_t>(image.width) * 4;
    data.reserve(data.size() + row * image.height);
    for (int y = image.height; y--;) data.append(reinterpret_cast<const char*>(&image.pixels[static_cast<std::size_t>(y) * image.width]), row);
    return memory(data.data(), data.size());
}

}

Rules rulesFrom(const Json& settings) {
    const auto& options = settings["clipboard"];
    Rules rules;
    rules.images = options["images"].asBool(true);
    rules.files = options["files"].asBool(true);
    for (const auto& name : options["exclude"].asArray()) if (auto value = utf8ToWide(name.asString()); value && !value->empty()) rules.exclude.push_back(*value);
    return rules;
}

Taken take(HWND owner, const Rules& rules, const Origin& origin) {
    Taken result;
    std::string dib;
    {
        const Opened opened(owner);
        if (!opened) {
            result.state = Taken::State::Busy;
            return result;
        }
        const auto& ids = formats();
        if (origin.sequence && origin.sequence != GetClipboardSequenceNumber()) {
            result.state = Taken::State::Changed;
            return result;
        }
        result.state = Taken::State::Own;
        if (IsClipboardFormatAvailable(ids.own)) return result;
        result.state = Taken::State::Private;
        if (IsClipboardFormatAvailable(ids.exclude) || IsClipboardFormatAvailable(ids.ignore)) return result;
        if (IsClipboardFormatAvailable(ids.history)) {
            const auto value = bytes(ids.history, 64);
            DWORD allowed = 0;
            std::memcpy(&allowed, value.data(), std::min(value.size(), sizeof(allowed)));
            if (!allowed) return result;
        }
        const auto listed = [&](const std::wstring& name) {
            return !name.empty() && std::ranges::any_of(rules.exclude, [&](const std::wstring& item) { return equalsIgnoreCase(item, name); });
        };
        const auto live = windowProgram(GetClipboardOwner());
        const auto front = origin.sequence ? origin.front : windowProgram(GetForegroundWindow());
        if (listed(live) || listed(origin.owner) || listed(front)) {
            result.state = Taken::State::Excluded;
            return result;
        }
        const auto& source = !live.empty() ? live : !origin.owner.empty() ? origin.owner : front;
        result.source = wideToUtf8(source).value_or("");
        result.state = Taken::State::Empty;
        if (auto paths = files(); !paths.empty()) {
            if (rules.files) result.content.files = std::move(paths);
        } else if (result.content.text = text(); !result.content.text.empty()) {
            result.content.html = untilZero(bytes(ids.html, textLimit));
            result.content.rtf = untilZero(bytes(ids.rtf, textLimit));
        } else if (rules.images) {
            result.content.image = bytes(ids.png, imageLimit);
            if (result.content.image.empty()) dib = bytes(IsClipboardFormatAvailable(CF_DIB) ? CF_DIB : CF_DIBV5, imageLimit);
        }
    }
    if (result.content.text.size() > textLimit) result.content = {};
    if (!dib.empty() || !result.content.image.empty()) {
        const auto image = decoded(dib.empty() ? result.content.image : bitmapFile(dib));
        if (!image || image->empty()) result.content.image.clear();
        else {
            if (!dib.empty()) {
                auto solid = *image;
                for (auto& color : solid.pixels) color |= 0xFF000000u;
                result.content.image = asText(screen::encode(solid, "png"));
            }
            result.thumbnail = smaller(*image);
        }
    }
    if (!result.content.empty()) result.state = Taken::State::Ok;
    return result;
}

std::string plainText(const Content& content) {
    if (!content.text.empty()) return content.text;
    std::string result;
    for (const auto& file : content.files) result += (result.empty() ? "" : "\r\n") + file;
    return result;
}

bool put(HWND owner, const Content& content, bool plain, bool keepOut, bool own) {
    const auto image = content.image.empty() ? std::nullopt : decoded(content.image);
    const Opened opened(owner);
    if (!opened || !EmptyClipboard()) return false;
    const auto& ids = formats();
    const DWORD no = 0;
    if (own) set(ids.own, memory(&no, sizeof(no)));
    if (keepOut) {
        set(ids.exclude, memory(&no, sizeof(no)));
        set(ids.history, memory(&no, sizeof(no)));
    }
    const auto text = plain || content.files.empty() ? plainText(content) : std::string();
    if (!text.empty()) {
        const auto value = utf8ToWide(text).value_or(L"");
        if (!set(CF_UNICODETEXT, memory(value.data(), value.size() * sizeof(wchar_t), sizeof(wchar_t)))) return false;
        if (plain) return true;
        if (!content.html.empty()) set(ids.html, memory(content.html.data(), content.html.size(), 1));
        if (!content.rtf.empty()) set(ids.rtf, memory(content.rtf.data(), content.rtf.size(), 1));
        return true;
    }
    if (!content.files.empty()) {
        const DWORD copy = DROPEFFECT_COPY;
        if (!set(CF_HDROP, dropFiles(content.files))) return false;
        set(ids.drop, memory(&copy, sizeof(copy)));
        return true;
    }
    if (!image) return false;
    const bool stored = set(ids.png, memory(content.image.data(), content.image.size()));
    return set(CF_DIB, bitmap(*image)) || stored;
}

}
