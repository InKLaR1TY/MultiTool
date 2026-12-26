#include "convert.h"
#include "tools.h"
#include "shared/process_launch.h"
#include "shared/settings.h"
#include "shared/strings.h"

#include <array>
#include <bcrypt.h>
#include <fstream>

namespace mt {
namespace {

ActionResult copyFiles(const ActionContext& context, bool nameOnly) {
    std::string text;
    for (const auto& file : context.files) {
        const auto path = std::filesystem::path(file);
        const auto value = wideToUtf8(nameOnly ? path.filename().native() : path.native());
        if (!value) return {false, {}, "error.convert.input", {}};
        if (!text.empty()) text += "\r\n";
        text += *value;
    }
    return {true, std::move(text), {}, {}};
}

struct Algorithm {
    BCRYPT_ALG_HANDLE value = nullptr;
    ~Algorithm() { if (value) BCryptCloseAlgorithmProvider(value, 0); }
};

struct Hash {
    BCRYPT_HASH_HANDLE value = nullptr;
    ~Hash() { if (value) BCryptDestroyHash(value); }
};

std::string sha256(BCRYPT_ALG_HANDLE algorithm, const std::filesystem::path& source) {
    const auto path = extendedPath(source);
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) return {};
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    Hash hash;
    if (BCryptCreateHash(algorithm, &hash.value, nullptr, 0, nullptr, 0, 0) < 0) return {};
    std::array<UCHAR, 65536> buffer{};
    while (file.read(reinterpret_cast<char*>(buffer.data()), static_cast<std::streamsize>(buffer.size())) || file.gcount()) {
        if (BCryptHashData(hash.value, buffer.data(), static_cast<ULONG>(file.gcount()), 0) < 0) return {};
    }
    if (!file.eof() || file.bad()) return {};
    std::array<UCHAR, 32> digest{};
    if (BCryptFinishHash(hash.value, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0) return {};
    constexpr char digits[] = "0123456789abcdef";
    std::string hex;
    for (const auto byte : digest) {
        hex += digits[byte >> 4];
        hex += digits[byte & 15];
    }
    return hex;
}

ActionResult hashFiles(const ActionContext& context, const Json&) {
    Algorithm algorithm;
    if (BCryptOpenAlgorithmProvider(&algorithm.value, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return {false, {}, "error.convert.hash", {}};
    std::string text;
    for (const auto& file : context.files) {
        const auto digest = sha256(algorithm.value, file);
        const auto name = wideToUtf8(std::filesystem::path(file).filename().native());
        if (digest.empty() || !name) return {false, {}, "error.convert.hash", {}};
        if (!text.empty()) text += "\r\n";
        text += digest;
        if (context.files.size() > 1) text += "  " + *name;
    }
    return {true, std::move(text), {}, {}};
}

ActionResult openTerminal(const ActionContext& context, const Json&) {
    std::error_code error;
    auto folder = std::filesystem::absolute(std::filesystem::path(context.files.front()), error);
    if (error) return {false, {}, "error.convert.input", {}};
    if (!std::filesystem::is_directory(folder, error)) folder = folder.parent_path();
    wchar_t system[MAX_PATH]{};
    const UINT length = GetSystemDirectoryW(system, MAX_PATH);
    if (!length || length >= MAX_PATH) return {false, {}, "error.convert.terminal", {}};
    std::string detail;
    const auto process = launchProcess(std::filesystem::path(system) / L"cmd.exe", {L"/D"}, &detail, folder, CREATE_NEW_CONSOLE);
    if (!process) return {false, {}, "error.convert.terminal", detail};
    return {true, {}, {}, {}};
}

ActionResult runConversion(const ActionContext& context, const Json& params) {
    const auto settings = Settings::load();
    const auto options = convertOptions(settings.root, params);
    if (options.target.empty()) return {false, {}, "error.action.params", {}};
    const auto configured = utf8ToWide(settings.root["engines"]["ffmpeg"].asString()).value_or(L"");
    auto folder = options.folder;
    if (!context.outputDirectory.empty()) folder = context.outputDirectory;
    std::function<void(ConvertProgress)> progress;
    if (context.progress) progress = [&context](ConvertProgress value) {
        context.progress({value.fraction, value.secondsRemaining, {}});
    };
    std::filesystem::path engine;
    ActionResult action;
    for (const auto& file : context.files) {
        if (engine.empty() && needsFfmpeg(detectFormat(file), options.target)) {
            engine = chooseFfmpeg(configured).path;
        }
        auto result = convertFile(file, options.target, engine, context.stop, progress, folder);
        if (result.cancelled) {
            action.cancelled = true;
            return action;
        }
        if (!result.errorKey.empty()) {
            action.errorKey = std::move(result.errorKey);
            action.errorDetail = std::move(result.errorDetail);
            return action;
        }
        if (!result.warningKey.empty()) action.notices.push_back({std::move(result.warningKey), std::move(result.warningDetail)});
        if (!action.text.empty()) action.text += "\r\n";
        action.text += wideToUtf8(result.output.native()).value_or("");
        action.outputs.push_back(std::move(result.output));
        for (auto& page : result.morePages) {
            action.text += "\r\n" + wideToUtf8(page.native()).value_or("");
            action.outputs.push_back(std::move(page));
        }
    }
    action.ok = true;
    return action;
}

}

void registerFileActions(ActionRegistry& registry) {
    registry.add({"file.convert", {"convert", "конвертировать"}, ContextKind::Files, {}, 1,
        {{"to", "string", {}, {}}}, "worker", "none", "file.convert"}, runConversion);
    registry.add({"file.copy_path", {"path", "путь"}, ContextKind::Files, {}, 1, {}, "palette", "copy", "file.copy_path"},
        [](const auto& context, const auto&) { return copyFiles(context, false); });
    registry.add({"file.copy_name", {"name", "имя"}, ContextKind::Files, {}, 1, {}, "palette", "copy", "file.copy_name"},
        [](const auto& context, const auto&) { return copyFiles(context, true); });
    registry.add({"file.hash", {"hash", "sha256", "хеш"}, ContextKind::Files, {}, 1, {}, "palette", "copy", "file.hash"}, hashFiles);
    registry.add({"file.open_terminal", {"terminal", "терминал"}, ContextKind::Files, {}, 1, {}, "palette", "none", "file.open_terminal"}, openTerminal);
    registerTools(registry);
}

}

