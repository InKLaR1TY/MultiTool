#include "support.h"
#include "screen/codes.h"
#include "shared/json.h"
#include "shared/paths.h"

#include <combaseapi.h>

using namespace mt;

namespace {

int digit(char c) { return c <= '9' ? c - '0' : c - 'a' + 10; }

screen::Bits unpack(const Json& rows) {
    const int size = static_cast<int>(rows.asArray().size());
    screen::Bits bits{size, size, {}};
    for (const auto& row : rows.asArray())
        for (int x = 0; x < size; ++x) bits.dark.push_back(static_cast<std::uint8_t>(digit(row.asString()[static_cast<std::size_t>(x / 4)]) >> (3 - x % 4) & 1));
    return bits;
}

screen::Image picture(const screen::Bits& bits, int scale, int margin) {
    const int side = (bits.width + margin * 2) * scale;
    screen::Image image(side, side, 0xFFFFFFFF);
    for (int y = 0; y < side; ++y) for (int x = 0; x < side; ++x)
        if (bits.at(x / scale - margin, y / scale - margin) && x / scale >= margin && y / scale >= margin) image.at(x, y) = 0xFF000000;
    return image;
}

}

MT_TEST(qr_from_the_page_is_read_by_the_project_reader) {
    const auto file = readFile(std::filesystem::path(MT_FIXTURES) / L"qr.json");
    MT_CHECK(file.has_value());
    const auto samples = parseJson(*file);
    MT_CHECK(samples && samples->asArray().size() > 8);
    for (const auto& sample : samples->asArray()) {
        const auto bits = unpack(sample["rows"]);
        const auto text = screen::decodeQrGrid(bits);
        MT_CHECK(text.has_value());
        MT_EQ(*text, sample["text"].asString());
        if (bits.width > 90) continue;
        const auto codes = screen::readCodes(picture(bits, 4, 4));
        MT_EQ(codes.size(), 1u);
        MT_EQ(codes.front().text, sample["text"].asString());
    }
}

MT_TEST(a_saved_qr_picture_is_readable) {
    test::clean();
    const auto samples = *parseJson(*readFile(std::filesystem::path(MT_FIXTURES) / L"qr.json"));
    const auto& sample = samples.asArray()[0];
    const auto bits = unpack(sample["rows"]);
    Json::Array rows;
    for (int y = 0; y < bits.height; ++y) {
        std::string row;
        for (int x = 0; x < bits.width; ++x) row += bits.at(x, y) ? '1' : '0';
        rows.push_back(row);
    }
    const auto file = dataDir() / L"code.png";
    Json input = Json::Object{{"rows", rows}, {"size", 500}, {"margin", 4}, {"dark", "#102060"}, {"light", "#fffff0"}, {"path", helpers::narrow(file.native())}};
    test::call("help.qr.save", input);
    MT_CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)));
    const auto image = screen::load(file);
    MT_CHECK(image.has_value());
    MT_EQ(image->width, 500);
    MT_EQ(image->at(0, 0), 0xFFFFFFF0u);
    const auto codes = screen::readCodes(*image);
    CoUninitialize();
    MT_EQ(codes.size(), 1u);
    MT_EQ(codes.front().text, sample["text"].asString());
    for (const auto& [key, value] : std::initializer_list<std::pair<const char*, Json>>{{"size", 20}, {"size", 100000}, {"margin", -1}, {"dark", "red"}, {"light", "#12345g"}, {"rows", Json::Array{"1"}}, {"path", "code.png"}}) {
        auto wrong = input;
        wrong[key] = value;
        MT_CHECK(!test::refusal("help.qr.save", wrong).empty());
    }
    MT_EQ(test::refusal("help.qr.save_svg", Json::Object{{"svg", "text"}, {"path", input["path"]}}), "tools.error.input");
}
