#include "formats/encoding.h"
#include "formats/io.h"
#include "paths.h"
#include "strings.h"
#include "web/module.h"

#include <windows.h>

#include <algorithm>

namespace mt::dev {
namespace {

constexpr std::uint64_t maxBytes = 5 * 1024 * 1024;

std::filesystem::path pathOf(const Json& input) {
    std::filesystem::path path = utf8ToWide(input["path"].asString()).value_or(L"");
    if (!path.is_absolute()) throw web::ToolError("tools.error.path");
    return path;
}

std::string stampOf(const std::filesystem::path& path) {
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!GetFileAttributesExW(formats::longPath(path).c_str(), GetFileExInfoStandard, &data)) return {};
    return std::to_string(static_cast<std::uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32 | data.ftLastWriteTime.dwLowDateTime) + ":"
        + std::to_string(static_cast<std::uint64_t>(data.nFileSizeHigh) << 32 | data.nFileSizeLow);
}

formats::Encoding encodingOf(const std::vector<std::uint8_t>& bytes) {
    const auto detected = formats::detectEncoding(bytes);
    if (detected.bom || detected.encoding == formats::Encoding::Utf8 || std::ranges::find(bytes, std::uint8_t{0}) != bytes.end()) return detected.encoding;
    const auto whole = formats::decodeText(bytes, formats::Encoding::Utf8);
    return whole && !whole->invalidSequences ? formats::Encoding::Utf8 : detected.encoding;
}

Json open(const Json& input, web::Call&) {
    const auto path = pathOf(input);
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) throw web::ToolError("tools.error.path");
    if (std::filesystem::file_size(path, error) > maxBytes) throw web::ToolError("error.large");
    const auto stamp = stampOf(path);
    const auto bytes = formats::readFileBytes(path, maxBytes);
    if (!bytes) throw web::ToolError("tools.error.io");
    const auto encoding = encodingOf(*bytes);
    auto text = formats::decodeText(*bytes, encoding);
    if (!text) throw web::ToolError("tools.error.io");
    auto& value = text->utf8;
    if (value.find('\0') != std::string::npos) throw web::ToolError("error.binary");
    const bool bom = value.starts_with("\xEF\xBB\xBF") || formats::detectEncoding(*bytes).bom;
    if (value.starts_with("\xEF\xBB\xBF")) value.erase(0, 3);
    const auto ends = formats::countLineEndings(value);
    return Json::Object{{"text", value}, {"encoding", formats::encodingName(encoding)}, {"bom", bom}, {"crlf", ends.dominant() == formats::LineEnding::CrLf}, {"stamp", stamp},
        {"mixed", ends.cr > 0 || (ends.lf > 0 && ends.crlf > 0)}, {"damaged", text->invalidSequences > 0}};
}

Json save(const Json& input, web::Call&) {
    const auto path = pathOf(input);
    if (!input["text"].isString()) throw web::ToolError("tools.error.input");
    const auto attributes = GetFileAttributesW(formats::longPath(path).c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) throw web::ToolError("tools.error.path");
    const auto& stamp = input["stamp"].asString();
    if (!stamp.empty() && attributes != INVALID_FILE_ATTRIBUTES && stampOf(path) != stamp) throw web::ToolError("dev.markdown.changed");
    std::string text;
    for (const char letter : input["text"].asString()) {
        if (letter == '\n' && input["crlf"].asBool()) text += '\r';
        if (letter != '\r') text += letter;
    }
    auto encoding = formats::encodingFromName(input["encoding"].asString()).value_or(formats::Encoding::Utf8);
    bool bom = input["bom"].asBool();
    auto encoded = formats::encodeText(text, encoding, {.bom = bom, .similarCharacters = false});
    if (encoded && !encoded->unrepresentable.empty()) {
        encoding = formats::Encoding::Utf8;
        bom = false;
        encoded = formats::encodeText(text, encoding);
    }
    if (!encoded) throw web::ToolError("tools.error.input");
    std::string reason;
    if (!writeFileAtomic(formats::longPath(path), formats::asText(encoded->bytes), &reason)) throw web::ToolError("tools.error.io", reason);
    return Json::Object{{"stamp", stampOf(path)}, {"encoding", formats::encodingName(encoding)}, {"bom", bom}};
}

}

void addMarkdown(web::Module& module) {
    module.operations["dev.markdown.open"] = open;
    module.operations["dev.markdown.save"] = save;
}

}
