#include "shared/strings.h"
#include "test.h"
#include "web/module.h"

#include <windows.h>

#include <filesystem>
#include <fstream>

namespace mt::dev { web::Module module(); }

using namespace mt;

namespace {

const Json all = Json::Array{"md5", "sha1", "sha256", "sha384", "sha512", "crc32"};

struct Folder {
    std::filesystem::path path = std::filesystem::temp_directory_path() / (L"mt-hash-тест-" + std::to_wstring(GetCurrentProcessId()));
    Folder() { std::filesystem::create_directories(path); }
    ~Folder() { std::error_code error; std::filesystem::remove_all(path, error); }
    Json file(const wchar_t* name, const std::string& text) const {
        std::ofstream(path / name, std::ios::binary) << text;
        return wideToUtf8((path / name).native()).value();
    }
};

Json run(const char* operation, const Json& input, web::Call call = {}) { return dev::module().operations.at(operation)(input, call); }

std::string failure(const char* operation, const Json& input, web::Call call = {}) {
    try { run(operation, input, std::move(call)); } catch (const web::ToolError& error) { return error.key; }
    return {};
}

}

MT_TEST(hash_text_gives_known_sums) {
    const auto values = run("dev.hash.text", Json::Object{{"text", "abc"}, {"algorithms", all}})["values"];
    MT_EQ(values["md5"].asString(), "900150983cd24fb0d6963f7d28e17f72");
    MT_EQ(values["sha1"].asString(), "a9993e364706816aba3e25717850c26c9cd0d89d");
    MT_EQ(values["sha256"].asString(), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    MT_CHECK(values["sha384"].asString().starts_with("cb00753f45a35e8bb5a03d699ac65007272c32ab0eded163"));
    MT_CHECK(values["sha512"].asString().starts_with("ddaf35a193617abacc417349ae204131"));
    MT_EQ(values["crc32"].asString(), "352441c2");
    MT_EQ(run("dev.hash.text", Json::Object{{"text", ""}, {"algorithms", Json::Array{"crc32"}}})["values"]["crc32"].asString(), "00000000");
}

MT_TEST(hash_makes_hmac) {
    const auto values = run("dev.hash.text", Json::Object{{"text", "what do ya want for nothing?"}, {"key", "Jefe"}, {"algorithms", Json::Array{"md5", "sha256"}}})["values"];
    MT_EQ(values["md5"].asString(), "750c783e6ab0b503eaa86e310a5db738");
    MT_EQ(values["sha256"].asString(), "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    MT_CHECK(!run("dev.hash.text", Json::Object{{"text", "a"}, {"key", ""}, {"algorithms", Json::Array{"sha1"}}})["values"]["sha1"].asString().empty());
    MT_EQ(failure("dev.hash.text", Json::Object{{"text", "a"}, {"key", "k"}, {"algorithms", Json::Array{"crc32"}}}), "tools.error.input");
}

MT_TEST(hash_reads_files_and_goes_on_after_a_failure) {
    const Folder folder;
    std::string large(3'500'000, 'a');
    const auto small = folder.file(L"имя.txt", "abc"), big = folder.file(L"big.bin", large), empty = folder.file(L"empty", "");
    std::vector<Json> seen;
    web::Call call;
    call.progress = [&](Json data) { seen.push_back(std::move(data)); };
    const auto folderName = wideToUtf8(folder.path.native()).value();
    const auto items = run("dev.hash.files", Json::Object{{"files", Json::Array{small, folderName, "relative.txt", big, empty}}, {"algorithms", Json::Array{"sha256", "crc32"}}}, call)["items"].asArray();
    MT_EQ(items.size(), 5u);
    MT_CHECK(items[0]["values"]["sha256"].asString().starts_with("ba7816bf"));
    MT_EQ(items[1]["error"].asString(), "tools.error.path");
    MT_EQ(items[2]["error"].asString(), "tools.error.path");
    MT_EQ(items[3]["size"].asInt(), 3'500'000);
    MT_EQ(items[3]["values"], run("dev.hash.text", Json::Object{{"text", large}, {"algorithms", Json::Array{"sha256", "crc32"}}})["values"]);
    MT_EQ(items[4]["values"]["crc32"].asString(), "00000000");
    MT_CHECK(!seen.empty() && seen.front()["total"].asInt() == 3'500'003);
}

MT_TEST(hash_can_be_stopped) {
    const Folder folder;
    std::stop_source source;
    source.request_stop();
    web::Call call;
    call.stop = source.get_token();
    MT_EQ(failure("dev.hash.files", Json::Object{{"files", Json::Array{folder.file(L"a", "a")}}, {"algorithms", all}}, call), "tools.error.cancelled");
}
