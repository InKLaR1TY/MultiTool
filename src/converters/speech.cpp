#include "speech.h"

#include "parts.h"
#include "engines/engine_run.h"
#include "shared/paths.h"
#include "shared/settings.h"
#include "shared/strings.h"

#include <algorithm>
#include <charconv>

namespace mt::converters {
namespace {

using Path = std::filesystem::path;

ActionResult stopped() {
    ActionResult result;
    result.cancelled = true;
    return result;
}

Path whisperModel(const Path& model, const Path& directory, std::stop_token stop) {
    if (std::ranges::all_of(model.native(), [](wchar_t ch) { return ch <= 127; })) return model;
    const auto local = directory / L"model.bin";
    if (CreateHardLinkW(local.c_str(), model.c_str(), nullptr)) return L"model.bin";
    const auto progress = [](LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD,
        HANDLE, HANDLE, LPVOID data) -> DWORD {
        return static_cast<const std::stop_token*>(data)->stop_requested() ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
    };
    return CopyFileExW(model.c_str(), local.c_str(), progress, &stop, nullptr, COPY_FILE_FAIL_IF_EXISTS) ? Path(L"model.bin") : Path{};
}

std::string repairedText(const std::string& text) {
    std::wstring wide(text.size(), L'\0');
    wide.resize(MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), static_cast<int>(wide.size())));
    return wideToUtf8(wide).value_or("");
}

void report(std::string_view line, const ActionContext& context, int& last) {
    if (!context.progress || !line.starts_with("whisper_print_progress_callback:")) return;
    const auto digit = line.find_first_of("0123456789");
    if (digit == line.npos) return;
    int value = 0;
    const auto end = line.data() + line.size();
    const auto parsed = std::from_chars(line.data() + digit, end, value);
    if (parsed.ec == std::errc{} && parsed.ptr != end && *parsed.ptr == '%' && value > last && value <= 100) {
        last = value;
        context.progress({0.1 + 0.89 * value / 100, {}, {}});
    }
}

}

ActionResult runSpeech(std::string_view id, const ActionContext& context, const Json& params) {
    if (id != "media.transcribe") return toolFailed("error.action.unknown");
    if (context.files.empty()) return toolFailed("error.action.params");
    if (context.stop.stop_requested()) return stopped();
    const auto option = [&](std::string_view key, std::string_view fallback) {
        return params[key].isNull() ? std::string(fallback) : params[key].asString();
    };
    const auto result = option("result", "txt");
    const auto language = option("language", "auto");
    const auto model = option("model", "auto");
    if ((result != "txt" && result != "srt" && result != "vtt") ||
        (language != "auto" && language != "ru" && language != "en") ||
        (model != "auto" && model != "tiny" && model != "base" && model != "small" && model != "turbo")) return toolFailed("error.action.params");

    std::error_code error;
    const auto source = extendedPath(std::filesystem::absolute(context.files.front(), error));
    if (error || !std::filesystem::is_regular_file(source, error)) return toolFailed("error.convert.missing");
    const auto settings = Settings::load();
    auto ffmpeg = engine("ffmpeg");
    if (ffmpeg.empty()) ffmpeg = findFfmpeg(utf8ToWide(settings.root["engines"]["ffmpeg"].asString()).value_or(L""));
    if (ffmpeg.empty()) return toolFailed("error.transcribe.ffmpeg");
    const auto whisper = engine("whisper-cpp");
    if (whisper.empty()) return toolFailed("error.transcribe.whisper");
    std::string modelId = "whisper-base";
    Path weights;
    for (const auto& [name, pack] : {std::pair{"turbo", "whisper-large-v3-turbo-q5_0"}, {"small", "whisper-small"}, {"base", "whisper-base"}, {"tiny", "whisper-tiny"}}) {
        if (model != "auto" && model != name) continue;
        if (model == name) modelId = pack;
        if (weights = engine(pack); weights.empty()) continue;
        modelId = pack;
        break;
    }
    if (weights.empty()) return toolFailed("error.transcribe.model", modelId);

    const WorkFolder temp(temporaryFolder()), output(outputFolder(context));
    if (temp.path().empty() || output.path().empty()) return toolFailed("error.convert.output");
    if (context.progress) context.progress({0, {}, {}});
    bool noAudio = false;
    const auto prepared = runEngine(ffmpeg, {L"-hide_banner", L"-nostdin", L"-protocol_whitelist", L"file", L"-i", source.native(),
        L"-map", L"0:a:0", L"-vn", L"-ac", L"1", L"-ar", L"16000", L"-c:a", L"pcm_s16le", L"audio.wav"}, context.stop,
        std::chrono::minutes(5), [&](std::string_view line) {
            noAudio = noAudio || (line.find("0:a:0") != line.npos && line.find("matches no streams") != line.npos);
        }, EnginePriority::Background, temp.path());
    if (prepared.cancelled || context.stop.stop_requested()) return stopped();
    if (noAudio) return toolFailed("error.convert.no_audio");
    if (!prepared.error.empty() || prepared.exitCode) return toolFailed("error.transcribe.audio");

    const auto localModel = whisperModel(weights, temp.path(), context.stop);
    if (context.stop.stop_requested()) return stopped();
    if (localModel.empty()) return toolFailed("error.transcribe.model_open", modelId);
    if (context.progress) context.progress({0.1, {}, {}});
    const auto type = utf8ToWide(result).value();
    const auto extension = L"." + type;
    int last = 0;
    const auto recognized = runEngine(whisper, {L"-m", localModel.native(), L"-l", utf8ToWide(language).value(),
        L"-f", L"audio.wav", L"-o" + type, L"-of", L"transcript", L"-pp"},
        context.stop, std::chrono::minutes(10), [&](std::string_view line) { report(line, context, last); },
        EnginePriority::Background, temp.path(), 8192, EngineSigns::AnyWork);
    if (recognized.cancelled || context.stop.stop_requested()) return stopped();
    if (!recognized.error.empty() || recognized.exitCode) return toolFailed("error.transcribe.failed");
    auto contents = readFile(temp.path() / (L"transcript" + extension));
    if (!contents) return toolFailed("error.transcribe.failed");
    if (!contents->empty() && !utf8ToWide(*contents)) contents = repairedText(*contents);
    const auto staged = output.path() / (L"transcript" + extension);
    if (!writeFileAtomic(staged, *contents)) return toolFailed("error.convert.output");
    if (context.stop.stop_requested()) return stopped();
    const auto saved = moveTo(staged, beside(context, L"", extension));
    if (saved.empty()) return toolFailed("error.convert.output");
    if (context.progress) context.progress({1, {}, {}});
    return toolDone({saved});
}

}
