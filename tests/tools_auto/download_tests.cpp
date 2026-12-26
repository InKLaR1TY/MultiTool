#include "engines/engines.h"
#include "shared/paths.h"
#include "shared/strings.h"
#include "test.h"
#include "web/module.h"

namespace mt::automation { web::Module module(); }

namespace {

using namespace mt;
using Path = std::filesystem::path;

struct Cases {
    Path folder = dataDir() / L"Папка загрузок";
    web::Module module = automation::module();

    Cases() {
        MT_CHECK(ownDataPlace());
        std::filesystem::create_directories(folder);
        for (const auto* id : {"yt-dlp", "ffmpeg"}) {
            const auto* info = findEngineInfo(id);
            MT_CHECK(info);
            const auto file = enginePackFolder(*info, enginePackRoot()) / info->file;
            std::filesystem::create_directories(file.parent_path());
            std::filesystem::copy_file(executableDir() / DOWNLOAD_FAKE, file, std::filesystem::copy_options::overwrite_existing);
        }
    }
    ~Cases() {
        std::error_code error;
        for (const auto* id : {"yt-dlp", "ffmpeg"})
            if (const auto* info = findEngineInfo(id)) std::filesystem::remove_all(enginePackFolder(*info, enginePackRoot()), error);
        std::filesystem::remove_all(folder, error);
    }
    Json run(std::string_view method, std::string_view url, web::Call& call, const char* quality = "720") {
        return module.operations.at("media.download." + std::string(method))(Json::Object{{"address", url}, {"quality", quality},
            {"folder", wideToUtf8(folder.native()).value()}, {"subtitles", true}}, call);
    }
    std::string error(std::string_view method, std::string_view url, web::Call call = {}) {
        try { run(method, url, call); } catch (const web::ToolError& error) {
            MT_CHECK(error.detail.empty());
            return error.key;
        }
        return {};
    }
};

}

MT_TEST(download_addresses_and_metadata) {
    Cases cases;
    for (const auto* url : {"--exec", "file:///file", "https://", "https:///item", "http://example.invalid/\n"}) {
        MT_EQ(cases.error("probe", url), "error.address");
        MT_EQ(cases.error("start", url), "error.address");
    }
    MT_EQ(cases.error("probe", "https://example.invalid/" + std::string(2048, 'x')), "error.address");
    web::Call call;
    const auto found = cases.run("probe", "https://example.invalid/video", call);
    MT_EQ(found["title"].asString(), "Моё видео");
    MT_EQ(found["uploader"].asString(), "Автор");
    MT_EQ(found["duration"].asDouble(), 42.5);
    MT_EQ(found["size"].asDouble(), 8000.0);
    MT_CHECK(found["heights"].asArray() == (Json::Array{1080, 720}));
    MT_CHECK(cases.run("probe", "https://example.invalid/list", call)["list"].asBool());
    MT_EQ(cases.error("start", "https://example.invalid/list"), "error.list");
    MT_EQ(cases.error("probe", "https://example.invalid/garbage"), "error.answer");
}

MT_TEST(download_unicode_progress_and_collision) {
    Cases cases;
    MT_CHECK(writeFileAtomic(cases.folder / L"Моё видео [id].mp4", "existing"));
    double percent = 0;
    web::Call call{{}, [&](Json data) { percent = data["percent"].asDouble(); }};
    const auto result = cases.run("start", "https://example.invalid/video", call);
    MT_EQ(percent, 40.0);
    const auto path = Path(utf8ToWide(result["path"].asString()).value());
    MT_CHECK(path.filename() == L"Моё видео [id] (2).mp4");
    MT_EQ(readFile(path).value_or(""), "complete");
    MT_CHECK(std::filesystem::is_regular_file(cases.folder / L"Моё видео [id] (2).ru.vtt"));
    MT_EQ(readFile(cases.folder / L"Моё видео [id].mp4").value_or(""), "existing");
    MT_CHECK(cases.run("start", "https://example.invalid/video", call, "mp3")["path"].asString().ends_with(".mp3"));
}

MT_TEST(download_cancels_process_tree_and_removes_partials) {
    Cases cases;
    std::stop_source stop;
    const auto result = cases.error("start", "https://example.invalid/cancel", {stop.get_token(), [&](Json) { stop.request_stop(); }});
    MT_CHECK(stop.stop_requested());
    MT_EQ(result, "tools.error.cancelled");
    MT_CHECK(std::filesystem::is_empty(cases.folder));
}

MT_TEST(download_failures_and_output_path) {
    Cases cases;
    MT_CHECK(writeFileAtomic(cases.folder / L"outside.mp4", "outside"));
    MT_EQ(cases.error("start", "https://example.invalid/escape"), "error.output");
    MT_EQ(cases.error("start", "https://example.invalid/fail"), "error.failed");
    MT_EQ(cases.error("start", "https://example.invalid/full"), "error.space");
    MT_EQ(cases.error("probe", "https://example.invalid/private"), "error.private");
    MT_EQ(cases.error("probe", "https://example.invalid/signin"), "error.signin");
    MT_EQ(cases.error("probe", "https://example.invalid/unsupported"), "error.unsupported");
    MT_EQ(cases.error("probe", "https://example.invalid/offline"), "error.network");
    MT_EQ(readFile(cases.folder / L"outside.mp4").value_or(""), "outside");
    MT_EQ(std::distance(std::filesystem::directory_iterator(cases.folder), std::filesystem::directory_iterator()), 1);
}

MT_TEST(download_engine_state_and_refusal) {
    Cases cases;
    web::Call call;
    const auto state = cases.module.operations.at("media.download.engine_state")(Json::Object{}, call);
    MT_EQ(state["name"].asString(), "yt-dlp");
    MT_EQ(state["host"].asString(), "github.com");
    MT_CHECK(state["installed"].asBool() && state["size"].asInt() > 0);
    bool refused = false;
    try { cases.module.operations.at("media.download.engine_fetch")(Json::Object{{"id", "../bad"}}, call); }
    catch (const web::ToolError& error) { refused = error.key == "error.engine"; }
    MT_CHECK(refused);
}
