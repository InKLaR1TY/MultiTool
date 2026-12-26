#include "common.h"

#include "shared/paths.h"
#include "shared/strings.h"

#include <cstdint>
#include <vector>

namespace mt::system {

std::wstring wide(std::string_view text) {
    auto result = utf8ToWide(text);
    if (!result) throw web::ToolError("tools.error.input");
    return std::move(*result);
}

std::string narrow(std::wstring_view text) {
    if (auto exact = wideToUtf8(text)) return std::move(*exact);
    std::wstring clean(text);
    for (std::size_t i = 0; i < clean.size(); ++i) {
        if (IS_HIGH_SURROGATE(clean[i]) && i + 1 < clean.size() && IS_LOW_SURROGATE(clean[i + 1])) ++i;
        else if (clean[i] >= 0xD800 && clean[i] <= 0xDFFF) clean[i] = 0xFFFD;
    }
    return wideToUtf8(clean).value_or("");
}

std::wstring lower(std::wstring text) {
    if (!text.empty()) CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    return text;
}

std::wstring textOf(const Json& input, std::string_view name, std::size_t limit) {
    if (!input[name].isString()) throw web::ToolError("tools.error.input");
    auto value = wide(input[name].asString());
    if (value.empty() || value.size() > limit || value.find(L'\0') != value.npos) throw web::ToolError("tools.error.input");
    return value;
}

std::string programTitle(const std::filesystem::path& program) {
    const auto size = program.empty() ? 0 : GetFileVersionInfoSizeExW(FILE_VER_GET_LOCALISED, program.c_str(), nullptr);
    if (!size) return {};
    std::vector<std::uint8_t> data(size);
    if (!GetFileVersionInfoExW(FILE_VER_GET_LOCALISED, program.c_str(), 0, size, data.data())) return {};
    struct Language { WORD language, page; };
    Language* languages = nullptr;
    UINT bytes = 0;
    if (!VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&languages), &bytes)) return {};
    for (UINT i = 0; i < bytes / sizeof(Language); ++i) {
        wchar_t name[64];
        swprintf_s(name, L"\\StringFileInfo\\%04x%04x\\FileDescription", languages[i].language, languages[i].page);
        wchar_t* value = nullptr;
        UINT length = 0;
        if (VerQueryValueW(data.data(), name, reinterpret_cast<void**>(&value), &length) && length > 1 && *value) return narrow(std::wstring_view(value, wcsnlen(value, length)));
    }
    return {};
}

std::wstring processPath(HANDLE process) {
    std::wstring path(32768, L'\0');
    auto size = static_cast<DWORD>(path.size());
    if (!process || !QueryFullProcessImageNameW(process, 0, path.data(), &size)) return {};
    path.resize(size);
    return path;
}

bool ownProgram(const std::filesystem::path& program, const std::filesystem::path& folder) {
    const auto name = lower(program.filename().native());
    return (name == L"mt.exe" || (name.starts_with(L"mt-") && name.ends_with(L".exe"))) && equalsIgnoreCase(program.parent_path().native(), folder.native());
}

bool ownProgram(const std::filesystem::path& program) { return ownProgram(program, executableDir()); }

void failWindows(std::string key, DWORD code) { throw web::ToolError(std::move(key), std::to_string(code)); }

void check(HRESULT result, std::string_view step) {
    if (SUCCEEDED(result)) return;
    char code[16];
    sprintf_s(code, "0x%08lX", static_cast<unsigned long>(result));
    throw web::ToolError("tools.error.failed", std::string(step) + ", " + code);
}

}
