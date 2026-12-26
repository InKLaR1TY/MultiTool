#include "web/module.h"

#include "convert/convert.h"
#include "engines/engine_run.h"
#include "engines/engines.h"
#include "shared/paths.h"
#include "shared/settings.h"
#include "shared/strings.h"
#include "shared/temp_marker.h"

#include <algorithm>
#include <objbase.h>
#include <set>
#include <utility>

namespace mt::automation {
namespace {

using Path = std::filesystem::path;
using Args = std::vector<std::wstring>;

std::wstring address(const Json& input) {
    auto value = utf8ToWide(input["address"].asString());
    if (!value || value->size() > 2048 || std::ranges::any_of(*value, [](wchar_t ch) {
        return ch <= 32 || (ch >= 127 && ch <= 159) || ch == L'\\';
    })) throw web::ToolError("error.address");
    auto scheme = value->substr(0, 8);
    std::ranges::transform(scheme, scheme.begin(), towlower);
    const auto first = scheme.starts_with(L"https://") ? 8U : scheme.starts_with(L"http://") ? 7U : 0U;
    if (!first || value->find_first_of(L"/?#", first) == first || value->size() == first) throw web::ToolError("error.address");
    return *value;
}

Args arguments() {
    Args args{L"--ignore-config", L"--no-exec", L"--no-playlist", L"--no-cookies-from-browser", L"--windows-filenames",
        L"--no-warnings", L"--newline", L"--no-plugin-dirs", L"--no-remote-components", L"--no-cache-dir",
        L"--color", L"never", L"--encoding", L"utf-8", L"--playlist-items", L"1"};
    const auto ffmpeg = findEngine("ffmpeg");
    const auto place = ffmpeg.state == EngineState::Ready ? ffmpeg.path : findFfmpeg(utf8ToWide(Settings::load().root["engines"]["ffmpeg"].asString()).value_or(L""));
    if (!place.empty()) args.insert(args.end(), {L"--ffmpeg-location", place.native()});
    return args;
}

std::string failure(std::string_view line) {
    if (!line.starts_with("ERROR:")) return {};
    const auto lower = asciiLower(line);
    const auto has = [&](std::string_view part) { return lower.find(part) != lower.npos; };
    if (has("no space") || has("disk full") || has("not enough space") || has("errno 28")) return "error.space";
    if (has("private") || has("removed") || has("video unavailable") || has("http error 404") || has("deleted")) return "error.private";
    if (has("sign in") || has("log in") || has("login") || has("authentication") || has("cookies")) return "error.signin";
    if (has("unsupported url") || has("no suitable extractor") || has("not a valid url")) return "error.unsupported";
    if (has("network") || has("timed out") || has("resolve") || has("connection") || has("urlopen error")) return "error.network";
    return "error.failed";
}

void run(const Path& executable, Args args, const std::wstring& url, web::Call& call, const Path& cwd,
    const std::function<void(std::string_view)>& parse, std::size_t lineLimit = 8192) {
    args.insert(args.end(), {L"--", url});
    std::string key;
    const auto done = runEngine(executable, args, call.stop, std::chrono::minutes(10), [&](std::string_view line) {
        if (auto error = failure(line); !error.empty() && (key.empty() || key == "error.failed")) key = std::move(error);
        parse(line);
    }, EnginePriority::Background, cwd, lineLimit, EngineSigns::AnyWork);
    web::stopIfAsked(call);
    if (done.error == "timeout") throw web::ToolError("error.timeout");
    if (!done.error.empty()) throw web::ToolError("error.failed");
    if (done.exitCode) throw web::ToolError(key.empty() ? "error.failed" : key);
}

Path downloader() {
    const auto found = findEngine("yt-dlp");
    if (found.state != EngineState::Ready) throw web::ToolError("error.engine");
    return found.path;
}

Json metadata(const Path& executable, const std::wstring& url, web::Call& call) {
    auto args = arguments();
    args.insert(args.end(), {L"--skip-download", L"--flat-playlist", L"--dump-single-json"});
    Json document;
    run(executable, std::move(args), url, call, {}, [&](std::string_view line) {
        if (line.starts_with('{')) {
            auto parsed = parseJson(line);
            if (parsed && parsed->isObject()) document = std::move(*parsed);
        }
    }, 4 * 1024 * 1024);
    const auto& data = std::as_const(document);
    const auto& type = data["_type"].asString();
    const bool list = type == "playlist" || type == "multi_video" || data["entries"].isArray();
    if (!list && data["title"].asString().empty()) throw web::ToolError("error.answer");
    std::set<std::int64_t, std::greater<>> unique;
    for (const auto& format : data["formats"].asArray()) {
        const auto height = format["height"].asInt();
        if (height > 0) unique.insert(height);
    }
    Json::Array heights;
    for (const auto height : unique) heights.emplace_back(height);
    const auto duration = data["duration"].asDouble();
    const auto bytes = [duration](const Json& format) {
        const auto reported = format["filesize"].asDouble(format["filesize_approx"].asDouble());
        return reported > 0 ? reported : std::max(0.0, format["tbr"].asDouble() * duration * 125);
    };
    double size = bytes(data);
    if (!size) for (const auto& format : data["requested_formats"].asArray()) size += bytes(format);
    return Json::Object{{"title", data["title"].asString()}, {"duration", duration},
        {"uploader", data["uploader"].asString()}, {"heights", std::move(heights)}, {"size", size}, {"list", list}};
}

std::string pathText(const Path& file) { return wideToUtf8(file.native()).value_or(""); }

Path defaultFolder() {
    const auto setting = Settings::load().root["media"];
    const auto path = utf8ToWide(setting["folder"].asString());
    return path && Path(*path).is_absolute() ? Path(*path) : homeDir() / L"Downloads";
}

struct Scratch {
    explicit Scratch(const Path& parent) {
        GUID id{};
        wchar_t name[40]{};
        if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id, name, static_cast<int>(std::size(name)))) throw web::ToolError("error.folder");
        path = parent / (L".multitool-" + std::wstring(name + 1, 8));
        if (!CreateDirectoryW(path.c_str(), nullptr)) throw web::ToolError("error.folder");
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_HIDDEN);
        marker = TempMarker(path);
    }
    ~Scratch() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
        if (!error) marker.release();
    }
    Path path;
    TempMarker marker;
};

bool plainFile(const Path& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT));
}

Path publish(const Path& reported, const Scratch& scratch, const Path& folder, bool subtitles) {
    std::error_code error;
    const auto staging = std::filesystem::canonical(scratch.path, error);
    const auto actual = std::filesystem::canonical(reported, error);
    if (error || !plainFile(reported) || actual.parent_path() != staging || staging.parent_path() != folder)
        throw web::ToolError("error.output");
    const auto stem = actual.stem().native();
    const auto name = actual.filename().native();
    std::vector<std::pair<Path, std::wstring>> sources{{actual, actual.extension().native()}};
    if (subtitles) {
        for (const auto& entry : std::filesystem::directory_iterator(staging)) {
            const auto filename = entry.path().filename().native();
            const auto extension = entry.path().extension();
            if (filename != name && filename.starts_with(stem + L".") && plainFile(entry.path()) &&
                (extension == L".vtt" || extension == L".srt" || extension == L".ass" || extension == L".ttml" || extension == L".srv3" ||
                 extension == L".srv2" || extension == L".srv1" || extension == L".json3" || extension == L".lrc"))
                sources.emplace_back(entry.path(), filename.substr(stem.size()));
        }
    }
    for (unsigned index = 1; index <= 10000; ++index) {
        const auto base = index == 1 ? stem : stem + L" (" + std::to_wstring(index) + L")";
        if (std::ranges::any_of(sources, [&](const auto& source) {
            return GetFileAttributesW((folder / (base + source.second)).c_str()) != INVALID_FILE_ATTRIBUTES;
        })) continue;
        std::vector<Path> saved;
        for (const auto& [source, ending] : sources) {
            auto target = folder / (base + ending);
            if (!MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) {
                const auto code = GetLastError();
                for (const auto& file : saved) DeleteFileW(file.c_str());
                throw web::ToolError(code == ERROR_DISK_FULL || code == ERROR_HANDLE_DISK_FULL ? "error.space" : "error.output");
            }
            saved.push_back(std::move(target));
        }
        return saved.front();
    }
    throw web::ToolError("error.output");
}

Json start(const Json& input, web::Call& call) {
    const auto url = address(input);
    const auto executable = downloader();
    const auto& quality = input["quality"].asString();
    const bool audio = quality == "mp3" || quality == "m4a";
    if (!audio && quality != "best" && quality != "1080" && quality != "720" && quality != "480")
        throw web::ToolError("tools.error.input");
    const auto chosen = utf8ToWide(input["folder"].asString());
    const auto directory = chosen && !chosen->empty() ? Path(*chosen) : defaultFolder();
    if (!chosen || !directory.is_absolute() || directory.native().find(L'\0') != std::wstring::npos) throw web::ToolError("error.folder");
    if (findEngine("ffmpeg").state != EngineState::Ready && findFfmpeg(utf8ToWide(Settings::load().root["engines"]["ffmpeg"].asString()).value_or(L"")).empty())
        throw web::ToolError("error.ffmpeg");
    if (metadata(executable, url, call)["list"].asBool()) throw web::ToolError("error.list");
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    if (error) throw web::ToolError("error.folder");
    const auto folder = std::filesystem::canonical(directory, error);
    if (error || !std::filesystem::is_directory(folder, error)) throw web::ToolError("error.folder");
    const Scratch scratch(folder);
    auto args = arguments();
    args.insert(args.end(), {L"--no-simulate", L"--no-overwrites", L"--progress", L"--progress-template",
        L"download:MT_PROGRESS:%(progress.{downloaded_bytes,total_bytes,total_bytes_estimate})j", L"--print",
        L"after_move:MT_PATH:%(filepath)j", L"-o", L"%(title).120s [%(id).40s].%(ext)s"});
    if (audio) {
        args.insert(args.end(), {L"-f", L"bestaudio/best", L"-x", L"--audio-format", utf8ToWide(quality).value()});
    } else if (quality != "best") {
        const auto limit = L"[height<=?" + utf8ToWide(quality).value() + L"]";
        args.insert(args.end(), {L"-f", L"bv*" + limit + L"+ba/b" + limit + L"/bv*" + limit});
    }
    const bool subtitles = input["subtitles"].asBool();
    if (subtitles) args.insert(args.end(), {L"--write-subs", L"--sub-langs", L"all,-live_chat"});
    Path reported;
    bool repeated = false;
    run(executable, std::move(args), url, call, scratch.path, [&](std::string_view line) {
        if (line.starts_with("MT_PROGRESS:") && call.progress) {
            const auto value = parseJson(line.substr(12));
            if (!value || !value->isObject()) return;
            const auto total = (*value)["total_bytes"].asDouble((*value)["total_bytes_estimate"].asDouble());
            const auto done = (*value)["downloaded_bytes"].asDouble();
            if (total > 0 && done >= 0) call.progress(Json::Object{{"percent", std::clamp(done * 100 / total, 0.0, 100.0)}});
        }
        if (line.starts_with("MT_PATH:")) {
            const auto value = parseJson(line.substr(8));
            const auto path = value ? utf8ToWide(value->asString()) : std::nullopt;
            if (!path || path->empty() || path->find(L'\0') != path->npos) return;
            if (!reported.empty()) repeated = true;
            reported = scratch.path / Path(*path);
        }
    });
    if (reported.empty() || repeated) throw web::ToolError("error.answer");
    web::stopIfAsked(call);
    return Json::Object{{"path", pathText(publish(reported, scratch, folder, subtitles))}};
}

}

void addDownload(web::Module& module) {
    module.operations["media.download.probe"] = [](const Json& input, web::Call& call) {
        const auto url = address(input);
        return metadata(downloader(), url, call);
    };
    module.operations["media.download.start"] = start;
    module.operations["media.download.folder"] = [](const Json&, web::Call&) { return Json::Object{{"folder", pathText(defaultFolder())}}; };
}

}
