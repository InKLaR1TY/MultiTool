#include "documents/legacy_read.h"

#include "legacy_fixture.h"

using namespace mt::documents;
using namespace documents_test;
using namespace documents_test::legacy;

namespace {

Bytes value32(std::uint32_t value) {
    Bytes bytes;
    append(bytes, value, 4);
    return bytes;
}

Bytes textbox(std::uint32_t kind, const Bytes& text, bool unicode) {
    auto records = record(0x0F9F, value32(kind));
    append(records, record(unicode ? 0x0FA0 : 0x0FA8, text));
    return records;
}

Bytes shape(const Bytes& records) {
    return record(0xF004, record(0xF00D, records, 15), 15);
}

Bytes drawing(const Bytes& shapes) {
    return record(0x040C, record(0xF002, record(0xF003, shapes, 15), 15), 15);
}

Bytes persist(std::uint32_t object, std::uint32_t id, std::uint32_t outlineCount = 0) {
    Bytes body(20);
    put(body, 0, object, 4);
    put(body, 8, outlineCount, 4);
    put(body, 12, id, 4);
    return record(0x03F3, body);
}

Bytes slide(std::uint32_t notes, const Bytes& shapes = {}) {
    Bytes atom(24);
    put(atom, 12, 0x80000000, 4);
    put(atom, 16, notes, 4);
    auto body = record(0x03EF, atom, 2);
    append(body, drawing(shapes));
    return record(0x03EE, body, 15);
}

Bytes note(std::uint32_t id, const Bytes& text, bool unicode) {
    Bytes atom(8);
    put(atom, 0, id, 4);
    auto body = record(0x03F1, atom, 1);
    append(body, drawing(shape(textbox(2, text, unicode))));
    return record(0x03F0, body, 15);
}

class PptFixture {
public:
    std::uint32_t add(const Bytes& object) {
        const auto offset = static_cast<std::uint32_t>(data.size());
        append(data, object);
        return offset;
    }

    void save(std::uint32_t root, std::uint32_t first, const std::vector<std::uint32_t>& offsets, bool encrypted = false) {
        Bytes directory;
        append(directory, (offsets.size() << 20) | first, 4);
        for (const auto offset : offsets) append(directory, offset, 4);
        const auto directoryAt = add(record(0x1772, directory));
        Bytes edit(encrypted ? 32u : 28u);
        put(edit, 8, currentEdit, 4);
        put(edit, 12, directoryAt, 4);
        put(edit, 16, root, 4);
        put(edit, 20, first + offsets.size(), 4);
        if (encrypted) put(edit, 28, first, 4);
        currentEdit = add(record(0x0FF5, edit));
    }

    Bytes compound() const {
        Bytes current(24);
        put(current, 0, 20, 4);
        put(current, 4, 0xE391C05F, 4);
        put(current, 8, currentEdit, 4);
        put(current, 14, 0x03F4, 2);
        put(current, 16, 3, 1);
        put(current, 20, 8, 4);
        return Compound(512).make({{u"PowerPoint Document", data}, {u"Current User", record(0x0FF6, current)}});
    }

    Bytes data;
    std::uint32_t currentEdit = 0;
};

}

MT_TEST(legacy_ppt_reads_latest_slide_text_titles_and_notes_in_presentation_order) {
    const Folder folder;
    const auto input = folder / L"edited.ppt";
    Bytes slides = persist(3, 0x101, 2);
    append(slides, textbox(1, narrow("Outline first\rOutline second"), false));
    append(slides, textbox(6, wide(u"\u0421\u043B\u0430\u0439\u0434"), true));
    append(slides, persist(2, 0x100));
    Bytes notes = persist(4, 0x200);
    append(notes, persist(5, 0x201));
    auto body = record(0x0FF0, slides, 15);
    append(body, record(0x0FF0, notes, 0x2F));
    PptFixture fixture;
    const auto root = fixture.add(record(0x03E8, body, 15));
    const auto previous = fixture.add(slide(0x200, shape(textbox(0, narrow("Obsolete"), false))));
    auto shapes = shape(record(0x0F9E, value32(1)));
    append(shapes, shape(record(0x0F9E, value32(0))));
    append(shapes, shape(textbox(4, narrow("Free\vbox"), false)));
    const auto logicalFirst = fixture.add(slide(0x201, shapes));
    const auto secondNote = fixture.add(note(0x100, narrow("Speaker two"), false));
    const auto firstNote = fixture.add(note(0x101, wide(u"\u0417\u0430\u043C\u0435\u0442\u043A\u0430\rSpeaker one"), true));
    fixture.save(1, 1, {root, previous, logicalFirst, secondNote, firstNote});
    auto newShapes = shape(textbox(0, narrow("Updated title"), false));
    append(newShapes, shape(textbox(4, narrow("caf\xE9"), false)));
    const auto replacement = fixture.add(slide(0x200, newShapes));
    fixture.save(1, 2, {replacement});
    write(input, fixture.compound());

    const auto document = readPpt(input);
    MT_CHECK(document);
    MT_EQ(document->blocks.size(), 6u);
    const auto& first = document->blocks.at(0);
    const auto& second = document->blocks.at(4);
    MT_CHECK(first.kind == Block::Kind::Heading && first.level == 1 && !first.pageBreakBefore);
    MT_CHECK(second.kind == Block::Kind::Heading && second.level == 1 && second.pageBreakBefore);
    MT_EQ(plainText(first.content), "\u0421\u043B\u0430\u0439\u0434");
    MT_EQ(plainText(document->blocks.at(1).content), "Outline first");
    MT_EQ(plainText(document->blocks.at(2).content), "Outline second");
    MT_EQ(plainText(document->blocks.at(3).content), "Free\nbox");
    MT_EQ(plainText(second.content), "Updated title");
    MT_EQ(plainText(document->blocks.at(5).content), "caf\u00E9");
    MT_EQ(document->notes.size(), 2u);
    MT_EQ(plainText(document->notes.at(0).at(0).content), "\u0417\u0430\u043C\u0435\u0442\u043A\u0430");
    MT_EQ(plainText(document->notes.at(0).at(1).content), "Speaker one");
    MT_EQ(plainText(document->notes.at(1).at(0).content), "Speaker two");
    const auto& firstRef = document->blocks.at(3).content.back();
    const auto& secondRef = document->blocks.at(5).content.back();
    MT_CHECK(firstRef.kind == Inline::Kind::Note && firstRef.index == 0);
    MT_CHECK(secondRef.kind == Inline::Kind::Note && secondRef.index == 1);
}

MT_TEST(legacy_ppt_rejects_bad_records_edit_links_and_excessive_depth) {
    const Folder folder;
    const auto input = folder / L"broken.ppt";
    const auto make = [](const Bytes& shapes) {
        PptFixture fixture;
        const auto root = fixture.add(record(0x03E8, record(0x0FF0, persist(2, 0x100), 15), 15));
        const auto onlySlide = fixture.add(slide(0, shapes));
        fixture.save(1, 1, {root, onlySlide});
        return fixture;
    };
    auto fixture = make({});
    write(input, fixture.compound());
    const auto untitled = readPpt(input);
    MT_CHECK(untitled && untitled->blocks.size() == 1 && untitled->blocks.at(0).kind == Block::Kind::Heading);
    ReadOptions options;
    options.maxXmlBytes = 64;
    hasError(readPpt(input, options), "error.documents.legacy_limit");
    put(fixture.data, fixture.currentEdit + 16, fixture.currentEdit, 4);
    write(input, fixture.compound());
    hasError(readPpt(input), "error.documents.ppt_invalid");

    fixture = make({});
    put(fixture.data, 4, 0xFFFFFFFFu, 4);
    write(input, fixture.compound());
    hasError(readPpt(input), "error.documents.ppt_invalid");
    fixture = make(shape(textbox(0, Bytes{1}, true)));
    write(input, fixture.compound());
    hasError(readPpt(input), "error.documents.ppt_invalid");
    fixture = make(shape(record(0x0F9E, value32(1000))));
    write(input, fixture.compound());
    hasError(readPpt(input), "error.documents.ppt_invalid");

    auto groups = shape(textbox(4, narrow("Deep"), false));
    for (unsigned i = 0; i < 70; ++i) groups = record(0xF003, groups, 15);
    fixture = make(groups);
    write(input, fixture.compound());
    hasError(readPpt(input), "error.documents.legacy_limit");

    fixture = make({});
    fixture.save(1, 1, {0}, true);
    write(input, fixture.compound());
    hasError(readPpt(input), "error.documents.legacy_password");
}
