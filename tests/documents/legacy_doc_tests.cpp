#include "documents/legacy_read.h"

#include "legacy_fixture.h"

using namespace mt::documents;
using namespace documents_test;
using namespace documents_test::legacy;

namespace {

constexpr std::size_t textStart = 1024;
constexpr std::size_t pairStart = 154;

struct Chunk {
    Bytes text;
    bool compressed;
};

class WordFixture {
public:
    WordFixture(const std::vector<Chunk>& chunks, std::size_t main, std::size_t notes = 0,
        std::uint16_t language = 0x0409, std::uint16_t flags = 0x0204) : word(textStart) {
        put(word, 0, 0xA5EC, 2);
        put(word, 2, 0x00C1, 2);
        put(word, 6, language, 2);
        put(word, 10, flags, 2);
        put(word, 12, 0x00BF, 2);
        put(word, 32, 14, 2);
        put(word, 62, 22, 2);
        put(word, 76, main, 4);
        put(word, 80, notes, 4);
        put(word, 152, 93, 2);
        put(word, 24, textStart, 4);

        Bytes cps(4), descriptors;
        std::size_t cp = 0;
        for (const auto& chunk : chunks) {
            const auto offset = word.size();
            if (chunk.compressed) cp += chunk.text.size();
            else cp += chunk.text.size() / 2;
            append(cps, cp, 4);
            append(descriptors, 0, 2);
            append(descriptors, chunk.compressed ? (2 * offset) | 0x40000000u : offset, 4);
            append(descriptors, 0, 2);
            append(word, chunk.text);
        }
        put(word, 28, word.size(), 4);
        append(cps, descriptors);
        Bytes clx{2};
        append(clx, cps.size(), 4);
        append(clx, cps);
        part(33, clx);
    }

    void part(std::size_t entry, const Bytes& contents) {
        put(word, pairStart + entry * 8, table.size(), 4);
        put(word, pairStart + entry * 8 + 4, contents.size(), 4);
        append(table, contents);
    }

    void propertyPage(bool paragraph, const std::vector<std::size_t>& boundaries, const std::vector<Bytes>& properties) {
        MT_EQ(boundaries.size(), properties.size() + 1);
        Bytes page(512);
        for (std::size_t i = 0; i < boundaries.size(); ++i) put(page, i * 4, boundaries[i], 4);
        auto location = std::size_t{510};
        for (std::size_t i = 0; i < properties.size(); ++i) {
            const auto& bits = properties[i];
            if (bits.empty()) continue;
            Bytes encoded;
            if (!paragraph) append(encoded, bits.size(), 1);
            else if (bits.size() % 2) append(encoded, (bits.size() + 1) / 2, 1);
            else {
                append(encoded, 0, 1);
                append(encoded, bits.size() / 2, 1);
            }
            append(encoded, bits);
            location = (location - encoded.size()) & ~std::size_t{1};
            std::ranges::copy(encoded, page.data() + location);
            put(page, boundaries.size() * 4 + i * (paragraph ? 13u : 1u), location / 2, 1);
        }
        page.back() = static_cast<std::uint8_t>(properties.size());
        word.resize((word.size() + 511) / 512 * 512);
        Bytes index;
        append(index, boundaries.front(), 4);
        append(index, boundaries.back(), 4);
        append(index, word.size() / 512, 4);
        part(paragraph ? 13 : 12, index);
        append(word, page);
    }

    Bytes compound(std::size_t sector = 512) {
        put(word, 64, word.size(), 4);
        std::vector<Stream> streams{{u"WordDocument", word}, {word[11] & 2 ? u"1Table" : u"0Table", table}};
        if (!data.empty()) streams.emplace_back(u"Data", data);
        return Compound(sector).make(streams);
    }

    Bytes word, table, data;
};

struct Modifier { std::uint16_t id; std::uint8_t value; };

Bytes paragraphProps(std::uint16_t style, std::initializer_list<Modifier> modifiers) {
    Bytes bytes;
    append(bytes, style, 2);
    for (const auto [id, value] : modifiers) {
        append(bytes, id, 2);
        append(bytes, value, 1);
    }
    return bytes;
}

}

MT_TEST(legacy_doc_reads_mixed_pieces_and_both_code_pages) {
    const Folder folder;
    const auto input = folder / L"mixed.doc";
    const auto ending = wide(u" \U0001F642 \u6771\u4EAC\r");
    WordFixture western({{narrow("caf\xE9"), true}, {ending, false}}, 4 + ending.size() / 2, 0, 0x0409, 0x0004);
    write(input, western.compound());
    const auto mixed = readDoc(input);
    MT_CHECK(mixed);
    MT_EQ(mixed->blocks.size(), 1u);
    MT_EQ(plainText(mixed->blocks.at(0).content), "caf\u00E9 \U0001F642 \u6771\u4EAC");

    const auto russian = narrow("M\xFCller \xD7 20\r");
    WordFixture eastern({{russian, true}}, russian.size(), 0, 0x0419);
    write(input, eastern.compound(4096));
    const auto cyrillic = readDoc(input);
    MT_CHECK(cyrillic);
    MT_EQ(plainText(cyrillic->blocks.at(0).content), "M\u00FCller \u00D7 20");
}

MT_TEST(legacy_doc_reads_styles_tables_hyperlinks_footnotes_and_pictures) {
    const Folder folder;
    const auto input = folder / L"formatted.doc";
    const std::string heading = "Heading\r";
    const std::string field = "\x13 HYPERLINK\r \"https://example.test/\" \\l \"part\" \x14" "Link"
        "\x13 REF hidden \x14" " nested" "\x15" "\x15"
        "\x13 HYPERLINK \"https://example.test/nested\" \x14" "Outside" "\x15"
        "\x13 HYPERLINK \"javascript:alert(1)\" \x14" "Safe label" "\x15";
    const std::string end = field + "\x02\x01\r";
    const std::string table = "A1\rA2\x07" "B\x07\x07" "C\x07" "D\x07\x07";
    const std::string main = heading + table + end;
    const std::string foot = "\x02" "Footnote\r\r";
    WordFixture fixture({{narrow(main + foot), true}}, main.size(), foot.size(), 0x0409, 0x020C);
    const auto next = textStart + heading.size();
    fixture.propertyPage(true, {textStart, next, next + 8, next + 9, next + 13, next + 14, textStart + main.size() + foot.size()},
        {paragraphProps(1, {{0x2403, 1}, {0x2406, 1}}), paragraphProps(0, {{0x2416, 1}}),
         paragraphProps(0, {{0x2416, 1}, {0x2417, 1}}), paragraphProps(0, {{0x2416, 1}}),
         paragraphProps(0, {{0x2416, 1}, {0x2417, 1}}), {}});
    const auto picCp = main.size() - 2;
    fixture.propertyPage(false, {textStart, next, textStart + picCp, textStart + picCp + 1, textStart + main.size() + foot.size()},
        {{0x35, 0x08, 1, 0x36, 0x08, 1, 0x43, 0x4A, 30, 0}, {}, {0x03, 0x6A, 0, 0, 0, 0, 0x55, 0x08, 1}, {}});
    fixture.part(1, {4, 0, 2, 0, 2, 0, 2, 0, 0, 0, 2, 0, 2, 0});
    Bytes refs, notes;
    append(refs, main.size() - 3, 4);
    append(refs, main.size(), 4);
    append(refs, 1, 2);
    for (const auto cp : {std::size_t{0}, foot.size() - 1, foot.size()}) append(notes, cp, 4);
    fixture.part(2, refs);
    fixture.part(3, notes);
    const Bytes png{137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 0, 1, 0, 0, 0, 1,
        8, 4, 0, 0, 0, 181, 28, 12, 2, 0, 0, 0, 11, 73, 68, 65, 84, 120, 218, 99, 252, 255, 31, 0, 3, 3, 2,
        0, 238, 254, 95, 89, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66, 96, 130};
    Bytes blip(17);
    append(blip, png);
    fixture.data.resize(68);
    put(fixture.data, 4, 68, 2);
    put(fixture.data, 6, 0x0064, 2);
    append(fixture.data, record(0xF004, {}, 15));
    append(fixture.data, record(0xF01E, blip, 0x6E00));
    put(fixture.data, 0, fixture.data.size(), 4);
    write(input, fixture.compound());

    const auto document = readDoc(input);
    MT_CHECK(document);
    MT_EQ(document->blocks.size(), 3u);
    const auto& title = document->blocks.at(0);
    MT_CHECK(title.kind == Block::Kind::Heading && title.level == 2 && title.align == Align::Center && title.keepWithNext);
    const auto& run = title.content.at(0);
    MT_CHECK(run.text == "Heading" && run.style.bold && run.style.italic && run.style.sizePt == 15);
    const auto& rows = document->blocks.at(1).rows;
    MT_CHECK(document->blocks.at(1).kind == Block::Kind::Table && rows.size() == 2);
    MT_CHECK(rows.at(0).cells.size() == 2 && rows.at(1).cells.size() == 2);
    MT_EQ(rows.at(0).cells.at(0).blocks.size(), 2u);
    MT_EQ(plainText(rows.at(0).cells.at(0).blocks.at(0).content), "A1");
    MT_EQ(plainText(rows.at(0).cells.at(0).blocks.at(1).content), "A2");
    MT_EQ(plainText(rows.at(1).cells.at(1).blocks.at(0).content), "D");
    const auto& body = document->blocks.at(2).content;
    MT_EQ(plainText(body), "Link nestedOutsideSafe label");
    MT_EQ(body.at(0).link, "https://example.test/#part");
    MT_EQ(body.at(1).link, "https://example.test/nested");
    MT_CHECK(body.at(2).link.empty());
    MT_CHECK(body.at(3).kind == Inline::Kind::Note && body.at(3).index == 0);
    MT_CHECK(body.at(4).kind == Inline::Kind::Image && body.at(4).index == 0);
    MT_EQ(plainText(document->notes.at(0).at(0).content), "Footnote");
    MT_EQ(document->pictures.at(0).type, "image/png");
    MT_EQ(document->pictures.at(0).bytes, png);

    ReadOptions options;
    options.maxPictureBytes = 1;
    const auto limited = readDoc(input, options);
    MT_CHECK(limited && limited->pictures.empty());
    MT_CHECK(std::ranges::find(limited->notices, "notice.documents.large_picture", &Notice::key) != limited->notices.end());
}

MT_TEST(legacy_doc_rejects_invalid_pieces_and_enforces_limits) {
    const Folder folder;
    const auto input = folder / L"broken.doc";
    WordFixture fixture({{wide(u"test\r"), false}}, 5);
    write(input, fixture.compound());
    ReadOptions options;
    options.maxXmlBytes = 64;
    hasError(readDoc(input, options), "error.documents.legacy_limit");
    put(fixture.word, 76, (8u << 20) + 1, 4);
    write(input, fixture.compound());
    hasError(readDoc(input), "error.documents.legacy_limit");
    put(fixture.word, 76, 5, 4);
    put(fixture.table, 5 + 8 + 2, 0x3FFFFFFEu, 4);
    write(input, fixture.compound());
    hasError(readDoc(input), "error.documents.doc_invalid");
}
