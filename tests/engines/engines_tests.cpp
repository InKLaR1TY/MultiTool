#include "engines/engines.h"
#include "shared/paths.h"
#include "test.h"

#include <algorithm>
#include <stdexcept>

namespace {

using namespace std::chrono_literals;

const std::string digest(64, 'a');

std::string single(std::string_view fields) {
    return std::string(R"({"version":1,"engines":[{"id":"tool","name":"Tool","kind":"program","version":"1.0")") +
        std::string(fields) + "}]}";
}

std::filesystem::path scratch(std::wstring_view name) {
    const auto path = std::filesystem::temp_directory_path() /
        (L"mt-engines-tests-" + std::to_wstring(GetCurrentProcessId())) / name;
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

void touch(const std::filesystem::path& file) {
    std::filesystem::create_directories(file.parent_path());
    if (!mt::writeFileAtomic(file, "x")) throw std::runtime_error("touch");
}

mt::EngineInfo program(std::string id, std::filesystem::path file) {
    mt::EngineInfo info;
    info.id = std::move(id);
    info.name = "Tool";
    info.kind = "program";
    info.version = "1";
    info.file = std::move(file);
    return info;
}

mt::EngineSearch quiet(std::filesystem::path configured, std::filesystem::path root) {
    return {std::move(configured), std::move(root), std::wstring{}, false};
}

}

MT_TEST(engines_load_full_entry) {
    const auto engines = mt::loadEngines(single(R"(,"url":"https://example.com/tool.zip","sha256":")" + digest +
        R"(","sizeBytes":10,"license":"MIT","archive":"zip","file":"bin/tool.exe","pathName":"tool.exe",)"
        R"("known":["%ProgramFiles%\\Tool\\tool.exe"],"versionArgs":["--version"],"versionPrefix":"tool")"));
    MT_CHECK(engines && engines->size() == 1);
    const auto& info = engines->front();
    MT_EQ(info.id, "tool");
    MT_EQ(info.file, std::filesystem::path(L"bin\\tool.exe"));
    MT_CHECK(info.sizeBytes && *info.sizeBytes == 10);
    MT_EQ(info.pathName, L"tool.exe");
    MT_CHECK(info.known.size() == 1 && info.known.front() == L"%ProgramFiles%\\Tool\\tool.exe");
    MT_CHECK(info.versionArgs && info.versionArgs->front() == L"--version");
    MT_EQ(info.versionPrefix, "tool");
}

MT_TEST(engines_reject_unsafe_fields) {
    for (const std::string_view fields : {
             R"(,"url":"http://example.com/tool.zip")", R"(,"sha256":"abc")", R"(,"sha256":")" "ABCDEF" R"(")",
             R"(,"file":"../tool.exe")", R"(,"file":"C:/tool.exe")", R"(,"file":"/tool.exe")", R"(,"file":"a/./b.exe")",
             R"(,"pathName":"bin\\tool.exe")", R"(,"sizeBytes":-1)", R"(,"sizeBytes":"10")", R"(,"known":"x")",
             R"(,"versionArgs":[1])", R"(,"versionPrefix":5)", R"(,"url":5)"}) {
        MT_CHECK(!mt::loadEngines(single(fields)));
    }
}

MT_TEST(engines_reject_bad_documents) {
    std::string error;
    MT_CHECK(!mt::loadEngines("{", &error) && error.starts_with("engines.parse"));
    MT_CHECK(!mt::loadEngines(R"({"version":2,"engines":[]})", &error) && error == "engines.format");
    MT_CHECK(!mt::loadEngines(R"({"version":1,"engines":{}})", &error) && error == "engines.format");
    MT_CHECK(!mt::loadEngines(R"({"version":1,"engines":[{"id":"Bad Id","name":"x","kind":"program","version":"1"}]})"));
    MT_CHECK(!mt::loadEngines(R"({"version":1,"engines":[{"id":"x","name":"x","kind":"script","version":"1"}]})"));
    MT_CHECK(!mt::loadEngines(R"({"version":1,"engines":[{"id":"x","name":"","kind":"program","version":"1"}]})"));
    const auto twice = R"({"version":1,"engines":[{"id":"x","name":"x","kind":"program","version":"1"},)"
                       R"({"id":"x","name":"y","kind":"program","version":"2"}]})";
    MT_CHECK(!mt::loadEngines(twice, &error) && error == "engines.duplicate: x");
    MT_CHECK(mt::loadEngines("\xEF\xBB\xBF" R"({"version":1,"engines":[]})", &error) && error.empty());
}

MT_TEST(engines_asset_matches_engine_packs) {
    const auto text = mt::readFile(mt::assetsDir() / L"engines.json");
    MT_CHECK(text.has_value());
    std::string error;
    const auto engines = mt::loadEngines(*text, &error);
    MT_CHECK(engines && error.empty());
    const auto packs = mt::parseJson(mt::readFile(MT_ENGINE_PACKS).value_or(""));
    MT_CHECK(packs && packs->isArray());
    for (const auto& pack : packs->asArray()) {
        const auto id = pack["id"].asString() == "ffmpeg-lgpl" ? std::string("ffmpeg") : pack["id"].asString();
        const auto found = std::ranges::find(*engines, id, &mt::EngineInfo::id);
        MT_CHECK(found != engines->end());
        if (found == engines->end()) continue;
        MT_EQ(found->url, pack["url"].asString());
        MT_EQ(found->sha256, pack["sha256"].asString());
        MT_EQ(found->license, pack["license"].asString());
        if (pack["sizeBytes"].isInt()) MT_CHECK(found->sizeBytes && *found->sizeBytes == static_cast<std::uint64_t>(pack["sizeBytes"].asInt()));
        else MT_CHECK(!found->sizeBytes);
    }
    const auto* ffmpeg = mt::findEngineInfo("ffmpeg");
    MT_CHECK(ffmpeg && ffmpeg->pathName == L"ffmpeg.exe" && ffmpeg->versionArgs.has_value());
    MT_EQ(mt::engineName("ffmpeg"), "FFmpeg");
    MT_EQ(mt::engineName("mt-no-such-engine"), "mt-no-such-engine");
}

MT_TEST(engines_pack_folder_names_are_plain) {
    mt::EngineInfo info;
    info.id = "pdfium";
    info.version = "chromium/8230";
    MT_EQ(mt::enginePackFolder(info, L"C:\\packs"), std::filesystem::path(L"C:\\packs\\pdfium\\chromium_8230"));
    info.version = "..";
    MT_EQ(mt::enginePackFolder(info, L"C:\\packs"), std::filesystem::path(L"C:\\packs\\pdfium\\_"));
    info.version = "b5907 (v1)";
    MT_EQ(mt::enginePackFolder(info, L"C:\\packs"), std::filesystem::path(L"C:\\packs\\pdfium\\b5907__v1_"));
}

MT_TEST(engines_path_directories_keep_absolute_entries) {
    const auto directories = mt::pathDirectories(std::wstring(L"C:\\a;relative;\"C:\\b c\";;D:"));
    MT_EQ(directories, (std::vector<std::filesystem::path>{L"C:\\a", L"C:\\b c"}));
    MT_CHECK(mt::pathDirectories(std::wstring{}).empty());
}

MT_TEST(engines_known_folders_expand_safely) {
    const auto root = scratch(L"known");
    touch(root / L"v1" / L"bin" / L"t.exe");
    touch(root / L"v2" / L"bin" / L"t.exe");
    const auto found = mt::expandKnownFolder((root / L"v*" / L"bin" / L"t.exe").native());
    MT_EQ(found.size(), std::size_t{2});
    if (found.size() == 2) MT_EQ(found.front(), root / L"v2" / L"bin" / L"t.exe");
    MT_CHECK(mt::expandKnownFolder((root / L"v1" / L".." / L"v2" / L"bin" / L"t.exe").native()).empty());
    MT_CHECK(mt::expandKnownFolder(L"%MT_NO_SUCH_VARIABLE_FOR_TESTS%\\t.exe").empty());
    MT_CHECK(mt::expandKnownFolder(L"relative\\t.exe").empty());
}

MT_TEST(engines_find_library_pack_folder) {
    const auto root = scratch(L"library");
    mt::EngineInfo info;
    info.id = "lib";
    info.name = "Lib";
    info.kind = "library";
    info.version = "2.0";
    std::filesystem::create_directories(mt::enginePackFolder(info, root));
    const auto status = mt::findEngine(info, quiet({}, root));
    MT_CHECK(status.state == mt::EngineState::Ready);
    MT_EQ(status.source, "pack");
    MT_EQ(status.version, "2.0");
    MT_CHECK(mt::findEngine(info, quiet({}, scratch(L"empty"))).state == mt::EngineState::Missing);
}

MT_TEST(engines_find_program_in_pack_and_reject_configured) {
    const auto root = scratch(L"program");
    const auto info = program("tool", L"bin\\tool.exe");
    touch(mt::enginePackFolder(info, root) / info.file);
    const auto packed = mt::findEngine(info, quiet({}, root));
    MT_CHECK(packed.state == mt::EngineState::Ready);
    MT_EQ(packed.source, "pack");
    MT_EQ(packed.version, "1");
    MT_EQ(packed.path.filename(), std::filesystem::path(L"tool.exe"));
    MT_CHECK(!packed.configuredRejected);

    touch(root / L"other.txt");
    const auto rejected = mt::findEngine(info, quiet(root / L"other.txt", root));
    MT_CHECK(rejected.state == mt::EngineState::Ready);
    MT_EQ(rejected.source, "pack");
    MT_CHECK(rejected.configuredRejected);

    const auto missing = mt::findEngine(info, quiet(root / L"absent.exe", scratch(L"none")));
    MT_CHECK(missing.state == mt::EngineState::Missing);
    MT_CHECK(missing.configuredRejected);
}

MT_TEST(engines_find_program_on_given_path_only) {
    const auto root = scratch(L"path");
    auto info = program("tool", {});
    info.pathName = L"mt-tool.exe";
    MT_CHECK(mt::findEngine(info, quiet({}, {})).state == mt::EngineState::Missing);
    touch(root / L"mt-tool.exe");
    const auto found = mt::findEngine(info, {{}, {}, root.native(), false});
    MT_CHECK(found.state == mt::EngineState::Ready);
    MT_EQ(found.source, "path");
}

MT_TEST(engines_unknown_id_is_missing) {
    const auto status = mt::findEngine("mt-no-such-engine");
    MT_CHECK(status.state == mt::EngineState::Missing);
    MT_CHECK(mt::availableEngines({"mt-no-such-engine"}).empty());
}

MT_TEST(engines_run_checks_path_and_stop) {
    MT_EQ(mt::runEngine(L"tool.exe", {}, {}, 1s).error, "engine.path");
    std::stop_source stop;
    stop.request_stop();
    MT_CHECK(mt::runEngine(L"C:\\mt-no-such-tool.exe", {}, stop.get_token(), 1s).cancelled);
    MT_EQ(mt::runEngine(L"C:\\Windows\\System32\\where.exe", {std::wstring(L"a\0b", 3)}, {}, 1s).error, "engine.argument");
}

MT_TEST(engines_run_counts_output_as_work) {
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    const auto ping = std::filesystem::path(system) / L"PING.EXE";
    const auto run = [&](mt::EngineSigns signs) {
        return mt::runEngine(ping, {L"-n", L"5", L"127.0.0.1"}, {}, std::chrono::milliseconds(2500), {}, mt::EnginePriority::Normal, {}, 8192, signs);
    };
    const auto working = run(mt::EngineSigns::AnyWork);
    MT_CHECK(working.error.empty() && !working.exitCode);
    MT_EQ(run(mt::EngineSigns::Reading).error, "timeout");
}
