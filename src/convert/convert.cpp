#include "engine.h"
#include "formats.h"
#include "shared/settings.h"
#include "shared/strings.h"

#include <algorithm>
#include <deque>
#include <fstream>

namespace mt {
namespace {

using convert::Format;
using convert::Media;
using convert::findFormat;

FileConverter& fileConverter() {
    static FileConverter converter;
    return converter;
}

constexpr ULONGLONG minimumFreeBytes = 16ULL * 1024 * 1024;

bool wicRoute(const Format& from, const Format& to) {
    return from.wic && to.wic;
}

ConvertResult failure(std::string key, std::string detail = {}) {
    ConvertResult result;
    result.errorKey = std::move(key);
    result.errorDetail = std::move(detail);
    return result;
}

ConvertResult saveFailure(DWORD code) {
    const bool full = code == ERROR_DISK_FULL || code == ERROR_HANDLE_DISK_FULL;
    return failure(full ? "error.convert.disk_full" : "error.convert.output", full ? "" : std::to_string(code));
}

bool isAnimatedWebp(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::binary);
    char header[21]{};
    if (!stream.read(header, sizeof(header))) return false;
    constexpr unsigned animationFlag = 2;
    return std::string_view(header + 12, 4) == "VP8X" && (static_cast<unsigned char>(header[20]) & animationFlag) != 0;
}

struct Names {
    std::filesystem::path shown;
    std::filesystem::path folder;
    std::wstring stem;
    std::wstring extension;
};

ConvertResult publish(convert::TempFile& temp, const Names& names, const std::wstring& page, std::stop_token stop) {
    for (unsigned index = 1; index <= 10000; ++index) {
        if (stop.stop_requested()) {
            ConvertResult cancelled;
            cancelled.cancelled = true;
            return cancelled;
        }
        const auto suffix = index == 1 ? L"" : L" (" + std::to_wstring(index) + L")";
        const auto name = names.stem + page + suffix + L"." + names.extension;
        const auto output = names.folder / name;
        if (MoveFileExW(temp.path().c_str(), output.c_str(), MOVEFILE_WRITE_THROUGH)) {
            temp.release();
            ConvertResult result;
            result.output = names.shown / name;
            return result;
        }
        const DWORD code = GetLastError();
        if (code != ERROR_ALREADY_EXISTS && code != ERROR_FILE_EXISTS &&
            (code != ERROR_ACCESS_DENIED || GetFileAttributesW(output.c_str()) == INVALID_FILE_ATTRIBUTES))
            return saveFailure(code);
    }
    return saveFailure(ERROR_FILE_EXISTS);
}

ConvertResult imageFailure(HRESULT code) {
    if (code == HRESULT_FROM_WIN32(ERROR_DISK_FULL)) return failure("error.convert.disk_full");
    return failure("error.convert.wic", std::to_string(static_cast<unsigned long>(code)));
}

struct Conversion {
    const std::filesystem::path& input;
    const Format& from;
    const Format& to;
    const std::filesystem::path& ffmpeg;
    std::stop_token stop;
    const std::function<void(ConvertProgress)>& progress;

    ConvertResult page(const std::filesystem::path& output, UINT frame, bool animated) const {
        if (wicRoute(from, to)) {
            const HRESULT status = convert::encodeImage(input, output, to.id, stop, frame);
            return FAILED(status) ? imageFailure(status) : ConvertResult{};
        }
        if (from.wic && to.media == Media::Image && !animated) {
            convert::TempFile decoded;
            std::string detail;
            if (!decoded.create(output.parent_path(), L"png", detail)) return failure("error.convert.output", detail);
            if (SUCCEEDED(convert::encodeImage(input, decoded.path(), "png", stop, frame)))
                return convert::encodeMedia(ffmpeg, decoded.path(), output, "png", to.id, false, stop, progress);
        }
        return convert::encodeMedia(ffmpeg, input, output, from.id, to.id, animated, stop, progress);
    }
};

}

void setFileConverter(FileConverter converter) {
    fileConverter() = std::move(converter);
}

bool isConvertTarget(std::string_view target) {
    const auto* format = findFormat(asciiLower(target));
    return format && std::ranges::any_of(convert::allFormats(), [&](const Format& from) { return convert::hasRoute(from, *format); });
}

bool needsFfmpeg(std::string_view from, std::string_view target) {
    const auto edges = convert::stageGraph().edgesBetween(from, asciiLower(target));
    return !edges.empty() && std::ranges::find(edges.front()->engines, "ffmpeg") != edges.front()->engines.end();
}

std::vector<std::string> targetsFor(const std::vector<std::wstring>& files) {
    return targetChoices(files).targets;
}

TargetChoices targetChoices(const std::vector<std::wstring>& files) {
    if (files.empty()) return {};
    const auto settings = Settings::load();
    const auto ffmpeg = findFfmpeg(utf8ToWide(settings.root["engines"]["ffmpeg"].asString()).value_or(L""));
    std::vector<std::string> inputs;
    for (const auto& file : files) {
        auto format = detectFormat(file);
        if (!findFormat(format)) return {};
        inputs.push_back(std::move(format));
    }

    EngineSet engines;
    if (!ffmpeg.empty()) engines.emplace("ffmpeg", ffmpeg);
    engines.merge(convert::enginesFrom(inputs));
    const auto reachable = convert::stageGraph().targets(inputs, engines, 1);
    TargetChoices choices;
    auto& targets = choices.targets;
    for (const auto& target : convert::allFormats()) {
        const auto found = std::ranges::find(reachable, target.id, &Target::format);
        if (found != reachable.end() && found->available()) targets.emplace_back(target.id);
    }
    const bool sameSource = std::ranges::all_of(inputs, [&](const std::string& source) { return source == inputs.front(); });
    if (sameSource && convertOptions(settings.root, {}).rememberFormat) {
        const auto remembered = rememberedTarget(inputs.front());
        if (std::ranges::find(targets, remembered) != targets.end()) choices.preferred = remembered;
    }
    return choices;
}

namespace {

bool cutShort(const std::filesystem::path& input, std::string_view format) {
    if (format != "jpg" && format != "png") return false;
    std::ifstream file(input, std::ios::binary | std::ios::ate);
    const auto size = static_cast<std::int64_t>(file.tellg());
    if (size < 64) return false;
    const auto count = format == "png" ? std::min<std::int64_t>(size, 1 << 20) : size / 2;
    if (count > (64 << 20)) return false;
    std::string tail(static_cast<std::size_t>(count), '\0');
    file.seekg(size - count);
    if (!file.read(tail.data(), count)) return false;
    return tail.find(format == "png" ? std::string_view("IEND") : std::string_view("\xFF\xD9")) == tail.npos;
}

}

ConvertResult convertFile(const std::filesystem::path& source, std::string_view target,
    const std::filesystem::path& ffmpeg, std::stop_token stop, const std::function<void(ConvertProgress)>& progress,
    const std::optional<std::filesystem::path>& folder) {
    ConvertResult cancelled;
    cancelled.cancelled = true;
    if (stop.stop_requested()) return cancelled;
    std::error_code error;
    const auto shown = std::filesystem::absolute(source, error);
    if (error || shown.native().find(L'\0') != std::wstring::npos) return failure("error.convert.input");
    const auto input = extendedPath(shown);
    if (!std::filesystem::exists(input, error)) return failure("error.convert.missing");
    const auto* from = findFormat(detectFormat(input));
    if (!from) return failure("error.convert.input");
    const auto* to = findFormat(asciiLower(target));
    const auto& graph = convert::stageGraph();
    if (!to || graph.edgesBetween(from->id, to->id).empty()) return failure("error.convert.route");
    if (from->id == "webp" && isAnimatedWebp(input)) return failure("error.convert.animated_webp");
    EngineSet engines;
    if (!ffmpeg.empty()) engines.emplace("ffmpeg", ffmpeg);
    const auto& needed = graph.edgesBetween(from->id, to->id).front()->engines;
    engines.merge(convert::enginesFrom({std::string(from->id)}, to->id));
    for (const auto& id : needed) {
        if (engines.contains(id)) continue;
        return id == "ffmpeg" ? failure("error.convert.engine_missing") : failure("error.convert.engine_absent", engineName(id));
    }

    const auto shownFolder = folder ? *folder : shown.parent_path();
    if (folder && (!folder->is_absolute() || !std::filesystem::is_directory(extendedPath(*folder), error)))
        return failure("error.convert.folder_missing", wideToUtf8(folder->native()).value_or(""));
    const Names names{shownFolder, extendedPath(shownFolder), (convert::doubleExtension(shown).empty() ? shown.stem() : shown.stem().stem()).native(), utf8ToWide(to->id).value()};
    ULARGE_INTEGER available{};
    if (GetDiskFreeSpaceExW(names.folder.c_str(), &available, nullptr, nullptr) && available.QuadPart < minimumFreeBytes)
        return failure("error.convert.disk_full");
    if (progress) progress({});
    if (!convert::isMedia(*from) || !convert::isMedia(*to)) {
        if (!fileConverter()) return failure("error.convert.unexpected");
        auto converted = fileConverter()({input, std::string(from->id), std::string(to->id), names.folder / (names.stem + L"." + names.extension), stop, progress});
        if (stop.stop_requested() && !converted.errorKey.empty()) return cancelled;
        if (!converted.output.empty()) converted.output = shownFolder / converted.output.filename();
        for (auto& page : converted.morePages) page = shownFolder / page.filename();
        if (progress && converted.errorKey.empty()) progress({1.0, 0.0});
        return converted;
    }

    std::vector<UINT> frames{0};
    if (from->wic && to->media == Media::Image) frames = convert::imageFrames(input);
    const bool animated = from->id == "gif" && (to->media == Media::Video || (to->id == "webp" && frames.size() > 1));
    if (from->id == "gif") frames.resize(1);

    const Conversion conversion{input, *from, *to, ffmpeg, stop, progress};
    std::deque<convert::TempFile> pages;
    ConvertResult result;
    for (const UINT frame : frames) {
        std::string detail;
        auto& page = pages.emplace_back();
        if (!page.create(names.folder, names.extension, detail)) {
            if (detail == std::to_string(ERROR_ACCESS_DENIED) || detail == std::to_string(ERROR_WRITE_PROTECT))
                return failure("error.convert.folder_access", wideToUtf8(shownFolder.native()).value_or(""));
            return failure("error.convert.output", detail);
        }
        result = conversion.page(page.path(), frame, animated);
        if (stop.stop_requested()) return cancelled;
        if (result.cancelled || !result.errorKey.empty()) return result;
        if (std::filesystem::file_size(page.path(), error) == 0 || error) {
            auto empty = failure("error.convert.empty");
            empty.log = result.log;
            return empty;
        }
        if (progress && frames.size() > 1)
            progress({static_cast<double>(pages.size()) / static_cast<double>(frames.size() + 1), std::nullopt});
    }

    for (std::size_t index = 0; index < pages.size(); ++index) {
        const auto number = pages.size() > 1 ? L"-" + std::to_wstring(index + 1) : std::wstring{};
        auto saved = publish(pages[index], names, number, stop);
        if (saved.cancelled || !saved.errorKey.empty()) {
            if (!result.output.empty()) DeleteFileW(extendedPath(result.output).c_str());
            for (const auto& page : result.morePages) DeleteFileW(extendedPath(page).c_str());
            return saved;
        }
        if (index == 0) result.output = std::move(saved.output);
        else result.morePages.push_back(std::move(saved.output));
    }
    if (progress) progress({1.0, 0.0});
    if (result.warningKey.empty() && cutShort(input, from->id)) result.warningKey = "notice.convert.cut_picture";
    return result;
}

}
