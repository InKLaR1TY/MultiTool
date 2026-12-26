#include "options.h"

#include "shared/paths.h"
#include "shared/strings.h"

#include <cwchar>
#include <utility>

namespace mt::palette {
namespace {

std::optional<long long> number(const std::wstring& text) {
    if (text.empty()) return std::nullopt;
    wchar_t* end = nullptr;
    errno = 0;
    const auto value = std::wcstoll(text.c_str(), &end, 10);
    if (errno || *end) return std::nullopt;
    return value;
}

}

MenuStyle parseStyle(std::string_view name) {
    return name == "list" ? MenuStyle::List : name == "grid" ? MenuStyle::Grid : MenuStyle::Radial;
}

std::optional<Options> parseOptions(const std::vector<std::wstring>& arguments) {
    if (arguments.empty()) return std::nullopt;
    Options options;
    std::optional<LONG> x, y;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const auto& name = arguments[i];
        if (name == L"--prewarm") {
            options.prewarm = true;
            continue;
        }
        if (name == L"--ask") {
            options.ask = true;
            continue;
        }
        if (name == L"--measure") {
            options.measure = true;
            continue;
        }
        if (i + 1 == arguments.size()) return std::nullopt;
        const auto& value = arguments[++i];
        if (name == L"--style") {
            if (value != L"radial" && value != L"list" && value != L"grid") return std::nullopt;
            options.style = parseStyle(wideToUtf8(value).value_or(""));
        } else if (name == L"--trigger") {
            if (value != L"hold" && value != L"click") return std::nullopt;
            options.hold = value == L"hold";
        } else if (name == L"--x" || name == L"--y") {
            const auto parsed = number(value);
            if (!parsed || !std::in_range<LONG>(*parsed)) return std::nullopt;
            (name == L"--x" ? x : y) = static_cast<LONG>(*parsed);
        } else if (name == L"--window") {
            const auto parsed = number(value);
            if (!parsed || *parsed < 0) return std::nullopt;
            options.window = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(*parsed));
        } else if (name == L"--menu") {
            if (value != L"tray") return std::nullopt;
            options.tray = true;
        } else if (name == L"--action") {
            const auto action = wideToUtf8(value);
            if (!action || action->empty()) return std::nullopt;
            options.action = *action;
        } else if (name == L"--files-from") {
            if (value.empty()) return std::nullopt;
            options.files = value;
        } else if (name == L"--render-test") {
            if (value.empty()) return std::nullopt;
            options.renderTest = value;
        } else {
            return std::nullopt;
        }
    }
    if (x.has_value() != y.has_value()) return std::nullopt;
    if (x) options.point = POINT{*x, *y};
    return options;
}

std::optional<std::vector<std::wstring>> takeFiles(const std::filesystem::path& path) {
    const auto source = readFile(path);
    DeleteFileW(path.c_str());
    if (!source) return std::nullopt;
    const auto data = parseJson(*source);
    if (!data || !data->isArray() || data->asArray().empty()) return std::nullopt;
    std::vector<std::wstring> files;
    for (const auto& entry : data->asArray()) {
        auto file = utf8ToWide(entry.asString());
        if (!file || file->empty() || file->find(L'\0') != file->npos) return std::nullopt;
        files.push_back(std::move(*file));
    }
    return files;
}

}
