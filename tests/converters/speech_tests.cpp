#include "converters/converters.h"
#include "convert/tools.h"
#include "engines/engines.h"
#include "shared/paths.h"
#include "test.h"

namespace {

using namespace mt;
using Path = std::filesystem::path;

struct Cases {
    Path folder = dataDir() / L"Речь с пробелом";

    Cases() {
        MT_CHECK(ownDataPlace());
        std::filesystem::create_directories(folder);
        for (const auto* name : {L"Пример видео.mp4", L"silent.mp4", L"failed.mp4"}) MT_CHECK(writeFileAtomic(folder / name, "video"));
        install("ffmpeg", true);
    }
    ~Cases() {
        std::error_code error;
        for (const auto* id : {"ffmpeg", "whisper-cpp", "whisper-base", "whisper-tiny"})
            if (const auto* info = findEngineInfo(id)) std::filesystem::remove_all(enginePackFolder(*info, enginePackRoot()), error);
        std::filesystem::remove_all(folder, error);
    }
    void install(std::string_view id, bool program) const {
        const auto* info = findEngineInfo(id);
        MT_CHECK(info);
        const auto target = enginePackFolder(*info, enginePackRoot()) / info->file;
        std::filesystem::create_directories(target.parent_path());
        if (program) std::filesystem::copy_file(executableDir() / SPEECH_FAKE, target, std::filesystem::copy_options::overwrite_existing);
        else MT_CHECK(writeFileAtomic(target, "model"));
    }
    ActionResult run(const wchar_t* name, const Json& options = {}, std::stop_source* stop = nullptr, bool* progressed = nullptr) const {
        converters::install();
        ActionContext context;
        context.files = {(folder / name).native()};
        if (stop) context.stop = stop->get_token();
        context.progress = [&](const ActionProgress& status) {
            if (!status.fraction || *status.fraction <= 0.4 || *status.fraction >= 0.9) return;
            if (progressed) *progressed = true;
            if (stop) stop->request_stop();
        };
        return runTool("media.transcribe", context, options);
    }
};

}

MT_TEST(speech_formats_progress_and_collision) {
    const Cases cases;
    cases.install("whisper-cpp", true);
    cases.install("whisper-base", false);
    MT_CHECK(writeFileAtomic(cases.folder / L"Пример видео.txt", "existing"));
    for (const auto* format : {"txt", "srt", "vtt"}) {
        bool progress = false;
        const auto result = cases.run(L"Пример видео.mp4", Json::Object{{"result", format}, {"language", "ru"}}, nullptr, &progress);
        MT_EQ(result.errorKey, "");
        MT_EQ(result.outputs.size(), 1U);
        MT_CHECK(progress);
        MT_EQ(Path(result.outputs.front()).extension().string(), std::string(".") + format);
        MT_EQ(readFile(result.outputs.front()).value_or(""), "Привет\n");
    }
    MT_CHECK(std::filesystem::exists(cases.folder / L"Пример видео (2).txt"));
    MT_EQ(readFile(cases.folder / L"Пример видео.txt").value_or(""), "existing");
}

MT_TEST(speech_missing_engines_no_audio_and_failed_exit) {
    const Cases cases;
    MT_EQ(cases.run(L"Пример видео.mp4").errorKey, "error.transcribe.whisper");
    cases.install("whisper-cpp", true);
    const auto missing = cases.run(L"Пример видео.mp4", Json::Object{{"model", "turbo"}});
    MT_EQ(missing.errorKey, "error.transcribe.model");
    MT_EQ(missing.errorDetail, "whisper-large-v3-turbo-q5_0");
    MT_EQ(cases.run(L"Пример видео.mp4").errorDetail, "whisper-base");
    cases.install("whisper-tiny", false);
    MT_EQ(cases.run(L"Пример видео.mp4").errorKey, "");
    MT_EQ(cases.run(L"Пример видео.mp4", Json::Object{{"model", "base"}}).errorDetail, "whisper-base");
    cases.install("whisper-base", false);
    MT_EQ(cases.run(L"silent.mp4").errorKey, "error.convert.no_audio");
    MT_EQ(cases.run(L"failed.mp4").errorKey, "error.transcribe.failed");
    MT_CHECK(!std::filesystem::exists(cases.folder / L"failed.txt"));
}

MT_TEST(speech_cancels_during_whisper) {
    const Cases cases;
    cases.install("whisper-cpp", true);
    cases.install("whisper-base", false);
    std::stop_source stop;
    const auto result = cases.run(L"Пример видео.mp4", Json::Object{{"language", "en"}}, &stop);
    MT_CHECK(result.cancelled && result.outputs.empty());
    MT_CHECK(!std::filesystem::exists(cases.folder / L"Пример видео.txt"));
}
