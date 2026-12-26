#include "fonts/fonts.h"
#include "test.h"

#include <array>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <utility>

namespace {

using namespace mt::fonts;
using Bytes = std::vector<std::uint8_t>;
using Tables = std::map<std::uint32_t, Bytes>;

std::uint32_t tag(std::string_view text) {
    std::uint32_t result = 0;
    for (const auto ch : text) result = (result << 8) | static_cast<unsigned char>(ch);
    return result;
}

void add16(Bytes& data, std::uint32_t value) {
    data.push_back(static_cast<std::uint8_t>(value >> 8));
    data.push_back(static_cast<std::uint8_t>(value));
}

void add32(Bytes& data, std::uint32_t value) {
    add16(data, value >> 16);
    add16(data, value & 0xffff);
}

void set16(Bytes& data, std::size_t at, std::uint32_t value) {
    data[at] = static_cast<std::uint8_t>(value >> 8);
    data[at + 1] = static_cast<std::uint8_t>(value);
}

void set32(Bytes& data, std::size_t at, std::uint32_t value) {
    set16(data, at, value >> 16);
    set16(data, at + 2, value & 0xffff);
}

std::uint32_t sum(const Bytes& data) {
    std::uint32_t total = 0;
    for (std::size_t i = 0; i < data.size(); ++i) total += std::uint32_t{data[i]} << (24 - (i % 4) * 8);
    return total;
}

void padded(Bytes& data) {
    data.resize((data.size() + 3) & ~std::size_t{3});
}

Bytes utf16(std::u16string_view text) {
    Bytes result;
    for (const auto ch : text) add16(result, ch);
    return result;
}

Bytes nameTable(std::u16string_view english, std::u16string_view russian) {
    struct Record {
        std::uint16_t language;
        std::uint16_t id;
        Bytes text;
    };
    const std::vector<Record> records{{0x409, 1, utf16(english)}, {0x409, 2, utf16(u"Regular")},
        {0x409, 4, utf16(std::u16string(english) + u" Regular")}, {0x419, 1, utf16(russian)}};
    Bytes table;
    add16(table, 0);
    add16(table, static_cast<std::uint32_t>(records.size()));
    add16(table, static_cast<std::uint32_t>(6 + 12 * records.size()));
    Bytes storage;
    for (const auto& record : records) {
        add16(table, 3);
        add16(table, 1);
        add16(table, record.language);
        add16(table, record.id);
        add16(table, static_cast<std::uint32_t>(record.text.size()));
        add16(table, static_cast<std::uint32_t>(storage.size()));
        storage.insert(storage.end(), record.text.begin(), record.text.end());
    }
    table.insert(table.end(), storage.begin(), storage.end());
    return table;
}

Bytes cmapTable() {
    struct Segment {
        std::uint32_t start;
        std::uint32_t end;
        std::uint32_t glyph;
    };
    constexpr std::array<Segment, 4> segments{{{0x401, 0x401, 1}, {0x410, 0x44f, 2}, {0x451, 0x451, 66}, {0xffff, 0xffff, 0}}};
    Bytes table;
    add16(table, 0);
    add16(table, 1);
    add16(table, 3);
    add16(table, 1);
    add32(table, 12);
    add16(table, 4);
    add16(table, 16 + 8 * static_cast<std::uint32_t>(segments.size()));
    add16(table, 0);
    add16(table, 2 * static_cast<std::uint32_t>(segments.size()));
    add16(table, 8);
    add16(table, 2);
    add16(table, 0);
    for (const auto& segment : segments) add16(table, segment.end);
    add16(table, 0);
    for (const auto& segment : segments) add16(table, segment.start);
    for (const auto& segment : segments) add16(table, (segment.glyph - segment.start) & 0xffff);
    for (std::size_t i = 0; i < segments.size(); ++i) add16(table, 0);
    return table;
}

Tables tables(std::u16string_view english, std::u16string_view russian, std::optional<std::uint16_t> fsType = std::uint16_t{0}) {
    Tables result;
    Bytes head(54);
    set32(head, 0, 0x10000);
    set32(head, 4, 0x10000);
    set32(head, 12, 0x5f0f3cf5);
    set16(head, 18, 1000);
    Bytes maxp;
    add32(maxp, 0x5000);
    add16(maxp, 70);
    result[tag("head")] = head;
    result[tag("maxp")] = maxp;
    result[tag("glyf")] = Bytes(4);
    result[tag("loca")] = Bytes(4);
    result[tag("cmap")] = cmapTable();
    result[tag("name")] = nameTable(english, russian);
    if (fsType) {
        Bytes os2(10);
        set16(os2, 8, *fsType);
        result[tag("OS/2")] = os2;
    }
    return result;
}

void directory(Bytes& file, const Tables& face) {
    const auto count = static_cast<std::uint32_t>(face.size());
    std::uint32_t power = 1;
    std::uint32_t selector = 0;
    while (power * 2 <= count) {
        power *= 2;
        ++selector;
    }
    add32(file, 0x10000);
    add16(file, count);
    add16(file, power * 16);
    add16(file, selector);
    add16(file, count * 16 - power * 16);
}

Bytes sfnt(const Tables& face) {
    Bytes file;
    directory(file, face);
    std::size_t offset = 12 + 16 * face.size();
    std::size_t head = 0;
    for (const auto& [name, table] : face) {
        if (name == tag("head")) head = offset;
        add32(file, name);
        add32(file, sum(table));
        add32(file, static_cast<std::uint32_t>(offset));
        add32(file, static_cast<std::uint32_t>(table.size()));
        offset += (table.size() + 3) & ~std::size_t{3};
    }
    for (const auto& entry : face) {
        file.insert(file.end(), entry.second.begin(), entry.second.end());
        padded(file);
    }
    set32(file, head + 8, 0xb1b0afba - sum(file));
    return file;
}

Bytes collection(const std::vector<Tables>& faces) {
    Bytes file;
    add32(file, tag("ttcf"));
    add32(file, 0x10000);
    add32(file, static_cast<std::uint32_t>(faces.size()));
    std::size_t at = 12 + 4 * faces.size();
    for (const auto& face : faces) {
        add32(file, static_cast<std::uint32_t>(at));
        at += 12 + 16 * face.size();
    }
    Bytes data;
    for (const auto& face : faces) {
        directory(file, face);
        for (const auto& [name, table] : face) {
            add32(file, name);
            add32(file, sum(table));
            add32(file, static_cast<std::uint32_t>(at + data.size()));
            add32(file, static_cast<std::uint32_t>(table.size()));
            data.insert(data.end(), table.begin(), table.end());
            padded(data);
        }
    }
    file.insert(file.end(), data.begin(), data.end());
    return file;
}

class Folder {
public:
    Folder() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() / ("mt-fonts-test-" + std::to_string(stamp));
        MT_CHECK(std::filesystem::create_directories(path));
    }

    ~Folder() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }

    std::filesystem::path put(std::string_view name, const Bytes& bytes) const {
        const auto file = path / name;
        std::ofstream output(file, std::ios::binary);
        output.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        MT_CHECK(output.good());
        return file;
    }

    std::filesystem::path path;
};

Bytes load(const std::filesystem::path& file) {
    std::ifstream input(file, std::ios::binary);
    std::ostringstream text;
    text << input.rdbuf();
    const auto value = text.str();
    Bytes result(value.size());
    if (!value.empty()) std::memcpy(result.data(), value.data(), value.size());
    return result;
}

std::string loadText(const std::filesystem::path& file) {
    const auto bytes = load(file);
    return {bytes.begin(), bytes.end()};
}

bool has(const Status& status, std::string_view key) {
    return std::ranges::any_of(status.notices, [&](const Notice& notice) { return notice.key == key; });
}

}

MT_TEST(inspect_reads_names_glyphs_and_russian_coverage) {
    Folder folder;
    const auto font = folder.put("test.ttf", sfnt(tables(u"Test Sans", u"Тест Санс")));
    const auto result = inspect(font);
    MT_CHECK(result.status);
    MT_EQ(result.info.outlines, Format::ttf);
    MT_EQ(result.info.faceCount, 1u);
    MT_EQ(result.info.en.family, "Test Sans");
    MT_EQ(result.info.en.subfamily, "Regular");
    MT_EQ(result.info.en.full, "Test Sans Regular");
    MT_EQ(result.info.ru.family, "Тест Санс");
    MT_EQ(result.info.glyphCount, 70);
    MT_EQ(result.info.russianLetters, 66);
    MT_EQ(result.info.cyrillicCodepoints, 66);
    MT_EQ(result.info.embeddingBits, std::optional<std::uint16_t>{std::uint16_t{0}});
    MT_CHECK(has(result.status, "notice.fonts.embedding"));

    const auto bare = folder.put("bare.ttf", sfnt(tables(u"Bare", u"Голый", std::nullopt)));
    const auto unknown = inspect(bare);
    MT_CHECK(unknown.status);
    MT_CHECK(!unknown.info.embeddingBits);
    MT_CHECK(has(unknown.status, "notice.fonts.embedding_unknown"));
}

MT_TEST(ttf_woff_round_trip_is_byte_exact) {
    Folder folder;
    const auto original = sfnt(tables(u"Test Sans", u"Тест Санс"));
    const auto font = folder.put("test.ttf", original);
    const auto packed = convert(font, folder.path / "test.woff", Format::woff);
    MT_CHECK(packed.status);
    const auto woff = load(packed.path);
    MT_CHECK(woff.size() > 44 && woff[0] == 'w' && woff[1] == 'O' && woff[2] == 'F' && woff[3] == 'F');
    const auto inspected = inspect(packed.path);
    MT_CHECK(inspected.status);
    MT_EQ(inspected.info.en.family, "Test Sans");
    MT_EQ(inspected.info.russianLetters, 66);
    const auto unpacked = convert(packed.path, folder.path / "back.ttf", Format::ttf);
    MT_CHECK(unpacked.status);
    MT_CHECK(load(unpacked.path) == original);
}

MT_TEST(convert_removes_signature_and_rejects_outline_change) {
    Folder folder;
    auto signedTables = tables(u"Test Sans", u"Тест Санс");
    Bytes signature;
    add32(signature, 1);
    add32(signature, 0);
    signedTables[tag("DSIG")] = signature;
    const auto font = folder.put("signed.ttf", sfnt(signedTables));
    const auto result = convert(font, folder.path / "plain.ttf", Format::ttf);
    MT_CHECK(result.status);
    MT_CHECK(has(result.status, "notice.fonts.signature_removed"));
    MT_CHECK(load(result.path) == sfnt(tables(u"Test Sans", u"Тест Санс")));
    const auto outlines = convert(font, folder.path / "plain.otf", Format::otf);
    MT_EQ(outlines.status.errorKey, "error.fonts.unsupported");
    MT_CHECK(!std::filesystem::exists(folder.path / "plain.otf"));
}

MT_TEST(damaged_fonts_report_checksum_invalid_woff2_and_io) {
    Folder folder;
    const auto table = tables(u"Test Sans", u"Тест Санс");
    auto damaged = sfnt(table);
    const auto flipped = 12 + 16 * table.size() + 1;
    damaged[flipped] = static_cast<std::uint8_t>(damaged[flipped] ^ 0x40);
    MT_EQ(inspect(folder.put("damaged.ttf", damaged)).status.errorKey, "error.fonts.checksum");
    auto truncated = sfnt(table);
    truncated.resize(20);
    MT_EQ(inspect(folder.put("short.ttf", truncated)).status.errorKey, "error.fonts.invalid");
    const Bytes woff2{'w', 'O', 'F', '2', 0, 1, 0, 0};
    MT_EQ(inspect(folder.put("web.woff2", woff2)).status.errorKey, "error.fonts.woff2");
    MT_EQ(inspect(folder.path / "missing.ttf").status.errorKey, "error.fonts.io");
    const auto failed = inspect(folder.put("damaged2.ttf", damaged));
    MT_CHECK(failed.info.en.family.empty() && failed.status.notices.empty());
}

MT_TEST(collection_selects_face_and_rejects_missing_face) {
    Folder folder;
    const auto font = folder.put("pair.ttc", collection({tables(u"First", u"Первый"), tables(u"Second", u"Второй")}));
    Options options;
    options.face = 1;
    const auto second = inspect(font, options);
    MT_CHECK(second.status);
    MT_EQ(second.info.faceCount, 2u);
    MT_EQ(second.info.en.family, "Second");
    MT_EQ(second.info.ru.family, "Второй");
    const auto single = convert(font, folder.path / "second.ttf", Format::ttf, options);
    MT_CHECK(single.status);
    const auto extracted = inspect(single.path);
    MT_CHECK(extracted.status);
    MT_EQ(extracted.info.faceCount, 1u);
    MT_EQ(extracted.info.en.family, "Second");
    MT_CHECK(load(single.path) == sfnt(tables(u"Second", u"Второй")));
    options.face = 2;
    MT_EQ(inspect(font, options).status.errorKey, "error.fonts.face");
    options.face = 1;
    MT_EQ(inspect(folder.put("one.ttf", sfnt(tables(u"One", u"Один"))), options).status.errorKey, "error.fonts.face");
}

MT_TEST(preview_embeds_only_installable_fonts) {
    Folder folder;
    const auto open = folder.put("open.ttf", sfnt(tables(u"Test Sans", u"Тест Санс")));
    const auto russian = preview(open, folder.path / "open.html", "ru");
    MT_CHECK(russian.status);
    const auto page = loadText(russian.path);
    MT_CHECK(page.starts_with("<!doctype html><html lang=\"ru\">"));
    MT_CHECK(page.find("@font-face{font-family:Specimen;src:url(data:font/woff;base64,d09GR") != std::string::npos);
    MT_CHECK(page.find("<h1>Тест Санс</h1>") != std::string::npos);
    MT_CHECK(page.find("66/66") != std::string::npos);
    MT_CHECK(!has(russian.status, "notice.fonts.preview_no_embedding"));

    const auto closed = folder.put("closed.ttf", sfnt(tables(u"Test <Sans>", u"Тест", std::uint16_t{2})));
    const auto english = preview(closed, folder.path / "closed.html", "en");
    MT_CHECK(english.status);
    const auto text = loadText(english.path);
    MT_CHECK(text.starts_with("<!doctype html><html lang=\"en\">"));
    MT_CHECK(text.find("@font-face") == std::string::npos);
    MT_CHECK(text.find("Test &lt;Sans") != std::string::npos);
    MT_CHECK(has(english.status, "notice.fonts.preview_no_embedding"));
}

MT_TEST(stop_and_progress_are_reported) {
    Folder folder;
    const auto font = folder.put("test.ttf", sfnt(tables(u"Test Sans", u"Тест Санс")));
    std::stop_source source;
    source.request_stop();
    Options stopped;
    stopped.stop = source.get_token();
    MT_EQ(inspect(font, stopped).status.errorKey, "error.fonts.cancelled");
    MT_EQ(convert(font, folder.path / "never.woff", Format::woff, stopped).status.errorKey, "error.fonts.cancelled");
    MT_CHECK(!std::filesystem::exists(folder.path / "never.woff"));

    std::vector<std::pair<std::uint64_t, std::uint64_t>> calls;
    Options watched;
    watched.progress = [&](std::uint64_t done, std::uint64_t total) { calls.emplace_back(done, total); };
    MT_CHECK(inspect(font, watched).status);
    MT_CHECK(!calls.empty());
    MT_CHECK((calls.back() == std::pair<std::uint64_t, std::uint64_t>{3000, 3000}));
    MT_CHECK(std::ranges::is_sorted(calls, {}, [](const auto& call) { return call.first; }));
    MT_CHECK(std::ranges::all_of(calls, [](const auto& call) { return call.first <= call.second; }));
}
