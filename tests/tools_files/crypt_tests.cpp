#include "area.h"
#include "crypt.h"

#include <array>

#include <algorithm>

namespace {

std::string pattern(std::size_t size) {
    std::string text(size, '\0');
    for (std::size_t i = 0; i < size; ++i) text[i] = static_cast<char>((i * 31 + i / 251) & 255);
    return text;
}

Json with(const std::string& path, std::string_view password, bool recycle = false) {
    return Json::Object{{"paths", Json::Array{path}}, {"password", password}, {"recycle", recycle}};
}

std::string problem(const Json& result) { return result["failed"].asArray().empty() ? std::string() : result["failed"].asArray()[0]["key"].asString(); }

void encrypt(const Area& area, std::wstring_view name, std::string_view password = "p") {
    MT_EQ(run("file.encrypt.run", with(area.text(name), password))["made"].asArray().size(), 1u);
}

std::string decrypt(const Area& area, std::wstring_view name, std::string_view password = "p") { return problem(run("file.decrypt.run", with(area.text(name), password))); }

}

MT_TEST(encryption_returns_the_same_bytes_for_all_sizes) {
    for (const auto size : {std::size_t(0), std::size_t(1), cryptChunk - 1, cryptChunk, cryptChunk + 1, 3 * cryptChunk}) {
        const Area area;
        const auto text = pattern(size);
        area.write(L"file.bin", text);
        encrypt(area, L"file.bin", "\xD0\xBF\xD0\xB0\xD1\x80\xD0\xBE\xD0\xBB\xD1\x8C");
        MT_CHECK(size < 100 || area.read(L"file.bin.mtenc").find(text.substr(0, 64)) == std::string::npos);
        DeleteFileW(area.path(L"file.bin").c_str());
        MT_EQ(decrypt(area, L"file.bin.mtenc", "\xD0\xBF\xD0\xB0\xD1\x80\xD0\xBE\xD0\xBB\xD1\x8C"), "");
        MT_CHECK(area.read(L"file.bin") == text);
        MT_EQ(area.names().size(), 2u);
    }
}

MT_TEST(encryption_tells_a_wrong_password_from_damage) {
    const Area area;
    area.write(L"a", pattern(3 * cryptChunk));
    encrypt(area, L"a");
    DeleteFileW(area.path(L"a").c_str());
    const auto good = area.read(L"a.mtenc");
    MT_EQ(decrypt(area, L"a.mtenc", "P"), "file.decrypt.error.password");
    const std::size_t header = good.size() - 3 * (cryptChunk + 16), piece = cryptChunk + 16;
    const auto refused = [&](std::string text) {
        area.write(L"a.mtenc", text);
        const auto key = decrypt(area, L"a.mtenc");
        MT_CHECK(!exists(area.path(L"a")));
        MT_EQ(area.names().size(), 1u);
        return key;
    };
    const auto changed = [&](std::size_t at) { auto text = good; text[at] ^= 1; return text; };
    for (const auto at : {std::size_t(9), std::size_t(20), header + 5, good.size() - 1}) MT_EQ(refused(changed(at)), "file.decrypt.error.damaged");
    MT_EQ(refused(good.substr(0, good.size() - 1)), "file.decrypt.error.damaged");
    MT_EQ(refused(good.substr(0, header + 2 * piece)), "file.decrypt.error.damaged");
    MT_EQ(refused(good.substr(0, header)), "file.decrypt.error.damaged");
    MT_EQ(refused(good.substr(0, 40)), "file.decrypt.error.damaged");
    MT_EQ(refused(good + "x"), "file.decrypt.error.damaged");
    MT_EQ(refused(good + good.substr(header + 2 * piece)), "file.decrypt.error.damaged");
    MT_EQ(refused(good.substr(0, header) + good.substr(header + piece, piece) + good.substr(header, piece) + good.substr(header + 2 * piece)), "file.decrypt.error.damaged");
    MT_EQ(refused("plain text"), "file.decrypt.error.format");
}

MT_TEST(encryption_replaces_nothing) {
    const Area area;
    area.write(L"a", "one"), area.write(L"a.mtenc", "busy");
    MT_EQ(problem(run("file.encrypt.run", with(area.text(L"a"), "p"))), "files.error.exists");
    MT_EQ(area.read(L"a.mtenc"), "busy");
    DeleteFileW(area.path(L"a.mtenc").c_str());
    encrypt(area, L"a");
    MT_EQ(decrypt(area, L"a.mtenc"), "files.error.exists");
    MT_EQ(area.read(L"a"), "one");
    MT_EQ(refusal("file.encrypt.run", with(area.text(L"a"), "")), "tools.error.input");
}

MT_TEST(encryption_recycles_the_source_only_after_success) {
    Area area;
    area.write(L"a", "one");
    MT_EQ(run("file.encrypt.run", with(area.text(L"a"), "p", true))["recycled"].asInt(), 1);
    MT_EQ(area.recycled.size(), 1u);
    MT_EQ(decrypt(area, L"a.mtenc"), "");
    MT_EQ(run("file.encrypt.run", with(area.text(L"a"), "p", true))["recycled"].asInt(), 0);
    MT_EQ(area.recycled.size(), 1u);
}

MT_TEST(encryption_wipes_the_password_and_differs_every_time) {
    const Json password = "secret";
    { const Secret secret(password); MT_EQ(secret.bytes().size(), 6u); }
    MT_EQ(password.asString(), std::string(6, '\0'));
    const Area area;
    area.write(L"a", "same"), area.write(L"b", "same");
    encrypt(area, L"a"), encrypt(area, L"b");
    MT_CHECK(area.read(L"a.mtenc") != area.read(L"b.mtenc"));
}

MT_TEST(encryption_can_be_stopped_and_leaves_nothing) {
    const Area area;
    area.write(L"a", pattern(3 * cryptChunk));
    std::stop_source source;
    const auto input = openForReading(area.path(L"a"));
    const web::Call call{source.get_token(), {}};
    Meter meter(call, 0);
    const Secret password(Json("p"));
    std::size_t pieces = 0;
    std::string key;
    try {
        encryptStream(input.get(), area.path(L"a"), password, [&](std::span<const std::uint8_t>) { if (++pieces == 2) source.request_stop(); }, meter, call);
    } catch (const web::ToolError& error) { key = error.key; }
    MT_EQ(key, "tools.error.cancelled");
    MT_EQ(pieces, 2u);
    { SafeOutput output(area.path(L"part")); output.write(std::array<std::uint8_t, 3>{1, 2, 3}); }
    MT_EQ(area.names().size(), 1u);
}
