#include "sheets/sheets.h"
#include "documents/write.h"
#include "formats/zip.h"
#include "test.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <utility>

namespace {

bool holds(std::string_view text, std::string_view part) {
    return text.find(part) != text.npos;
}

using namespace mt::sheets;
using namespace std::string_view_literals;

class Folder {
public:
    Folder() : path_(std::filesystem::current_path() / std::format(L"mt-sheets-test-{}-{}-{}",
        GetCurrentProcessId(), GetTickCount64(), ++count_)) {
        MT_CHECK(std::filesystem::create_directory(path_));
    }
    ~Folder() {
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(path_, error)) {
            std::filesystem::remove(entry.path(), error);
        }
        std::filesystem::remove(path_, error);
    }
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    std::filesystem::path operator/(const wchar_t* name) const { return path_ / name; }
    const std::filesystem::path& path() const { return path_; }

private:
    static inline int count_ = 0;
    std::filesystem::path path_;
};

using Part = std::pair<std::string, std::string>;

void writeZip(const std::filesystem::path& path, const std::vector<Part>& parts) {
    auto file = mt::formats::OutputFile::create(path);
    MT_CHECK(file);
    mt::formats::ZipWriter zip(**file);
    for (const auto& [name, content] : parts) MT_CHECK(zip.add(name, mt::formats::asBytes(content)));
    MT_CHECK(zip.finish());
    MT_CHECK((*file)->commit());
}

void writeText(const std::filesystem::path& path, std::string_view content) {
    auto file = mt::formats::OutputFile::create(path);
    MT_CHECK(file);
    MT_CHECK((*file)->write(mt::formats::asBytes(content)));
    MT_CHECK((*file)->commit());
}

std::string readPart(const std::filesystem::path& path, std::string_view part) {
    const auto zip = mt::formats::ZipReader::open(path);
    MT_CHECK(zip);
    const auto bytes = zip->read(part, 8388608);
    MT_CHECK(bytes);
    return std::string(mt::formats::asText(*bytes));
}

bool has(const auto& result, std::string_view key) {
    return std::ranges::any_of(result.notices, [key](const auto& notice) { return notice.key == key; });
}

Workbook sample() {
    Workbook book(2);
    auto& first = book[0];
    first.name = "Смета";
    first.rows = {{"Наименование", "Сумма", "Код", "Текст"},
                  {"  Позиция\tA\r\nB  ", "12.5", "00023", "=A1<&>"},
                  {"Объединено", "", "12345678901234567890", "_x0041_"}};
    first.merges = {{{2, 0}, {2, 1}}};
    book[1].name = "Hidden";
    book[1].visibility = Visibility::Hidden;
    book[1].rows = {{"id"}, {"7"}};
    return book;
}

std::vector<Part> xlsxParts(std::string sheet, bool date1904 = false) {
    return {
        {"_rels/.rels", R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships"><Relationship Id="app" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="/custom/book.xml"/></Relationships>)"},
        {"custom/book.xml", std::string(R"(<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"
            xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships"><workbookPr date1904=")")
            + (date1904 ? "1" : "0") + R"("/><sheets><sheet name="Итоги" sheetId="8" r:id="a"/><sheet name="Архив" sheetId="2" state="veryHidden" r:id="b"/></sheets></workbook>)"},
        {"custom/_rels/book.xml.rels", R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">
            <Relationship Id="b" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="tabs/b.xml"/>
            <Relationship Id="s" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/sharedStrings" Target="strings.xml"/>
            <Relationship Id="a" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="../tabs/some%20sheet.xml"/>
            <Relationship Id="t" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles" Target="styles.xml"/>
            </Relationships>)"},
        {"custom/strings.xml", R"(<sst xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
            <si><r><rPr><b/></rPr><t>Общий </t></r><r><t>текст</t></r><rPh><t>skip</t></rPh></si></sst>)"},
        {"custom/styles.xml", R"(<styleSheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">
            <numFmts><numFmt numFmtId="165" formatCode="#,##0.00 [$₽-419]"/>
            <numFmt numFmtId="166" formatCode="00000000000000000000"/>
            <numFmt numFmtId="167" formatCode="0.00E+00"/><numFmt numFmtId="168" formatCode="yyyy-mm-dd hh:mm:ss"/>
            <numFmt numFmtId="169" formatCode="# ?/?"/></numFmts>
            <cellXfs><xf numFmtId="0"/><xf numFmtId="14"/><xf numFmtId="21"/><xf numFmtId="10"/>
            <xf numFmtId="165"/><xf numFmtId="166"/><xf numFmtId="167"/><xf numFmtId="168"/><xf numFmtId="169"/></cellXfs></styleSheet>)"},
        {"tabs/some sheet.xml", std::move(sheet)},
        {"custom/tabs/b.xml", R"(<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main"><sheetData/></worksheet>)"},
        {"custom/vbaProject.bin", "fixture"}
    };
}

std::string worksheet(std::string_view content) {
    return std::string(R"(<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">)") + std::string(content) + "</worksheet>";
}

std::string odsContent(std::string_view styles, std::string_view body) {
    return std::string(R"(<office:document-content xmlns:office="urn:oasis:names:tc:opendocument:xmlns:office:1.0"
        xmlns:table="urn:oasis:names:tc:opendocument:xmlns:table:1.0"
        xmlns:text="urn:oasis:names:tc:opendocument:xmlns:text:1.0"
        xmlns:style="urn:oasis:names:tc:opendocument:xmlns:style:1.0"
        xmlns:number="urn:oasis:names:tc:opendocument:xmlns:datastyle:1.0"><office:automatic-styles>)")
        + std::string(styles) + "</office:automatic-styles><office:body><office:spreadsheet>"
        + std::string(body) + "</office:spreadsheet></office:body></office:document-content>";
}

void createSqliteFixture(const std::filesystem::path& path, const char* sql) {
    const auto dll = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    MT_CHECK(dll);
    using Open = int (*)(const wchar_t*, void**);
    using Exec = int (*)(void*, const char*, int (*)(void*, int, char**, char**), void*, char**);
    using Close = int (*)(void*);
    const auto open = std::bit_cast<Open>(GetProcAddress(dll, "sqlite3_open16"));
    const auto exec = std::bit_cast<Exec>(GetProcAddress(dll, "sqlite3_exec"));
    const auto close = std::bit_cast<Close>(GetProcAddress(dll, "sqlite3_close"));
    MT_CHECK(open && exec && close);
    void* db = nullptr;
    const auto opened = open(path.c_str(), &db);
    const auto result = opened ? opened : exec(db, sql, nullptr, nullptr, nullptr);
    if (db) close(db);
    FreeLibrary(dll);
    MT_EQ(opened, 0);
    MT_EQ(result, 0);
}

}

MT_TEST(xlsm_relationships_order_and_cached_display_values) {
    const Folder folder;
    const auto path = folder / L"test.xlsm";
    writeZip(path, xlsxParts(worksheet(R"(<sheetData>
        <row r="1"><c r="A1" t="s"><v>0</v></c><c r="B1" t="inlineStr"><is><r><t>inline </t></r><r><t>text</t></r></is></c>
        <c r="D1" t="b"><v>1</v></c><c r="E1" t="e"><v>#DIV/0!</v></c><c r="F1" t="str"><f>CONCAT(A1,B1)</f><v>result</v></c>
        <c r="G1"><f>SUM(2,3)</f><v>5</v></c><c r="H1"><f>SUM(2,3)</f></c></row>
        <row r="3"><c r="A3" s="1"><v>60</v></c><c s="2"><v>0.5</v></c><c s="3"><v>0.125</v></c>
        <c s="4"><v>1234.5</v></c><c s="5"><v>12345678901234567</v></c><c s="6"><v>12345</v></c>
        <c s="7"><v>45292.5</v></c><c s="8"><v>1.5</v></c><c><v>12345678901234567890</v></c></row>
        </sheetData><mergeCells count="1"><mergeCell ref="A4:C5"/></mergeCells>)")));
    const auto result = readWorkbook(Format::Xlsm, path);
    MT_CHECK(result);
    MT_EQ(result.value.size(), 2u);
    const auto& first = result.value.front();
    const auto& second = result.value.back();
    MT_EQ(first.name, "Итоги");
    MT_EQ(second.name, "Архив");
    MT_EQ(second.visibility, Visibility::VeryHidden);
    MT_EQ(first.rows[0], (mt::data::Row{"Общий текст", "inline text", "", "TRUE", "#DIV/0!", "result", "5", ""}));
    MT_CHECK(first.rows[1].empty());
    MT_CHECK(first.rows[2].front().find("29") != std::string::npos && first.rows[2].front().find("00") != std::string::npos);
    MT_EQ(first.rows[2], (mt::data::Row{first.rows[2].front(), "12:00:00", "12.50%", "1,234.50 ₽",
          "00012345678901234567", "1.23E+04", "2024-01-01 12:00:00", "1.5", "12345678901234567890"}));
    MT_EQ(first.merges, (std::vector<Merge>{{{3, 0}, {4, 2}}}));
    MT_EQ(first.numbers, (std::vector<Address>{{0, 6}, {2, 7}}));
    MT_CHECK(has(result, "notice.sheets.macros"));
    MT_CHECK(has(result, "notice.sheets.formulas"));
    MT_CHECK(has(result, "notice.sheets.missing_cache"));
    MT_CHECK(has(result, "notice.sheets.number_format"));
}

MT_TEST(xlsx_alternate_epoch) {
    const Folder folder;
    const auto path = folder / L"dates.xlsx";
    writeZip(path, xlsxParts(worksheet("<sheetData><row><c s=\"1\"><v>0</v></c></row></sheetData>"), true));
    const auto result = readWorkbook(Format::Xlsx, path);
    MT_CHECK(result);
    MT_CHECK(result.value.front().rows.front().front().find("04") != std::string::npos);
}

MT_TEST(xlsx_round_trip_types_layout_and_existing_file) {
    const Folder folder;
    const auto path = folder / L"table.xlsx";
    writeText(path, "existing");
    auto book = sample();
    book[0].rows.push_back({"123456789012345", "1234567890123456", "0.1", "42", std::string("a\0b", 3)});
    book[1].visibility = Visibility::VeryHidden;
    book[1].inferNumbers = false;
    const auto output = writeWorkbook(Format::Xlsx, path, book);
    MT_CHECK(output);
    MT_EQ(output.value, folder / L"table (2).xlsx");
    const auto previous = mt::formats::readFileBytes(path, 16);
    MT_CHECK(previous);
    MT_EQ(mt::formats::asText(*previous), "existing");
    const auto xml = readPart(output.value, "xl/worksheets/sheet1.xml");
    MT_CHECK(holds(xml, "<cols>") && holds(xml, R"(<c r="A1" s="1" t="inlineStr">)"));
    MT_CHECK(holds(xml, R"(<c r="B2"><v>12.5</v></c>)"));
    MT_CHECK(holds(xml, R"(<c r="A4"><v>123456789012345</v></c>)"));
    MT_CHECK(holds(xml, R"(<c r="B4" t="inlineStr">)") && holds(xml, R"(<c r="C4"><v>0.1</v></c>)"));
    const auto result = readWorkbook(Format::Xlsx, output.value);
    MT_CHECK(result);
    MT_EQ(result.value.size(), 2u);
    for (std::size_t i = 0; i < book.size(); ++i) {
        MT_EQ(result.value[i].name, book[i].name);
        MT_EQ(result.value[i].rows, book[i].rows);
        MT_EQ(result.value[i].merges, book[i].merges);
        MT_EQ(result.value[i].visibility, book[i].visibility);
    }
    MT_CHECK(result.value[1].numbers.empty());
}

MT_TEST(xlsx_refuses_excel_limits_bad_names_and_macros_output) {
    const Folder folder;
    const auto path = folder / L"too_big.xlsx";
    Workbook book(1);
    book[0].rows.resize(maxRows + 1);
    MT_EQ(writeWorkbook(Format::Xlsx, path, book).errorKey, "error.sheets.rows");
    book[0].rows.clear();
    book[0].rows.push_back({std::string(32768, 'x')});
    MT_EQ(writeWorkbook(Format::Xlsx, path, book).errorKey, "error.sheets.cell_length");
    book[0].rows.clear();
    book[0].name = "Bad/Name";
    MT_EQ(writeWorkbook(Format::Xlsx, path, book).errorKey, "error.sheets.sheet_name");
    MT_EQ(writeWorkbook(Format::Xlsm, path, book).errorKey, "error.sheets.unsupported");
    MT_CHECK(std::filesystem::is_empty(folder.path()));
}

MT_TEST(xlsx_rejects_invalid_relationships_entities_and_crossing_merges) {
    const Folder folder;
    auto parts = xlsxParts(worksheet("<sheetData/>"));
    parts[0].second.replace(parts[0].second.find("/custom/book.xml"), 16, "../../../escape.xml");
    const auto path = folder / L"bad.xlsx";
    writeZip(path, parts);
    MT_EQ(readWorkbook(Format::Xlsx, path).errorKey, "error.sheets.syntax");
    const auto entity = folder / L"entity.xlsx";
    writeZip(entity, xlsxParts("<!DOCTYPE worksheet [<!ENTITY e 'text'>]>" + worksheet("<sheetData><row><c t=\"str\"><v>&e;</v></c></row></sheetData>")));
    MT_EQ(readWorkbook(Format::Xlsx, entity).errorKey, "error.sheets.syntax");
    const auto overlap = folder / L"overlap.xlsx";
    writeZip(overlap, xlsxParts(worksheet(R"(<sheetData/><mergeCells><mergeCell ref="A1:C3"/><mergeCell ref="C2:D5"/></mergeCells>)")));
    MT_EQ(readWorkbook(Format::Xlsx, overlap).errorKey, "error.sheets.invalid");
}

MT_TEST(ods_cached_text_styles_repeats_and_headers) {
    const Folder folder;
    const auto path = folder / L"ods.ods";
    writeZip(path, {{"content.xml", odsContent(R"(
        <style:style style:name="hidden" style:family="table"><style:table-properties table:display="false"/></style:style>
        <style:style style:name="pct" style:family="table-cell" style:data-style-name="P"/>
        <style:style style:name="date" style:family="table-cell" style:data-style-name="D"/>
        <number:percentage-style style:name="P"><number:number number:decimal-places="2"/><number:text>%</number:text></number:percentage-style>
        <number:date-style style:name="D"><number:year number:style="long"/><number:text>-</number:text><number:month number:style="long"/><number:text>-</number:text><number:day number:style="long"/></number:date-style>)",
        R"(<table:table table:name="Итоги">
        <table:table-header-rows><table:table-row><table:table-cell office:value-type="string"><text:p>A<text:s text:c="2"/><text:span>Б</text:span><text:tab/>V</text:p><text:p>2</text:p></table:table-cell></table:table-row></table:table-header-rows>
        <table:table-row table:number-rows-repeated="2">
        <table:table-cell table:number-columns-repeated="2" office:value-type="float" office:value="5" table:formula="of:=2+3"/>
        <table:table-cell table:style-name="pct" office:value-type="percentage" office:value="0.125"/>
        <table:table-cell table:style-name="date" office:value-type="date" office:date-value="2024-01-02"/>
        <table:table-cell office:value-type="currency" office:value="100" office:currency="RUB"><text:p>100 ₽</text:p></table:table-cell>
        <table:table-cell office:value-type="time" office:time-value="PT36H5M2S"/>
        </table:table-row><table:table-row><table:table-cell table:number-columns-spanned="2"><text:p>Merge</text:p></table:table-cell>
        <table:covered-table-cell/></table:table-row><table:table-row table:number-rows-repeated="1048572"><table:table-cell table:number-columns-repeated="16384"/></table:table-row>
        </table:table><table:table table:name="Archive" table:style-name="hidden"/>)")}});
    const auto output = readWorkbook(Format::Ods, path);
    MT_CHECK(output);
    MT_EQ(output.value.size(), 2u);
    const auto& sheet = output.value.front();
    MT_EQ(sheet.headerRows, 1u);
    MT_EQ(sheet.rows.size(), 4u);
    MT_EQ(sheet.rows[0][0], "A  Б\tV\n2");
    MT_EQ(sheet.rows[1], (mt::data::Row{"5", "5", "12.50%", "2024-01-02", "100 ₽", "36:05:02"}));
    MT_EQ(sheet.rows[2], sheet.rows[1]);
    MT_EQ(sheet.merges, (std::vector<Merge>{{{3, 0}, {3, 1}}}));
    MT_EQ(output.value.back().visibility, Visibility::Hidden);
    MT_CHECK(has(output, "notice.sheets.formulas"));
}

MT_TEST(ods_round_trip_text_types_and_manifest) {
    const Folder folder;
    const auto book = sample();
    const auto output = writeWorkbook(Format::Ods, folder / L"test.ods", book);
    MT_CHECK(output);
    const auto zip = mt::formats::ZipReader::open(output.value);
    MT_CHECK(zip);
    MT_EQ(zip->entries().front().name, "mimetype");
    MT_EQ(zip->entries().front().method, 0);
    MT_EQ(readPart(output.value, "mimetype"), "application/vnd.oasis.opendocument.spreadsheet");
    MT_CHECK(holds(readPart(output.value, "META-INF/manifest.xml"), "content.xml"));
    MT_CHECK(holds(readPart(output.value, "content.xml"), R"(office:value-type="float" office:value="12.5")"));
    const auto result = readWorkbook(Format::Ods, output.value);
    MT_CHECK(result);
    MT_EQ(result.value.size(), 2u);
    auto rows = book[0].rows;
    MT_EQ(result.value[0].name, book[0].name);
    MT_EQ(result.value[0].rows, rows);
    MT_EQ(result.value[0].merges, book[0].merges);
    MT_EQ(result.value[1].rows, book[1].rows);
    MT_EQ(result.value[1].visibility, book[1].visibility);
}

MT_TEST(ods_rejects_bombs_and_invalid_spans) {
    const Folder folder;
    const auto path = folder / L"repeat.ods";
    writeZip(path, {{"content.xml", odsContent({}, R"(<table:table table:name="A">
        <table:table-row table:number-rows-repeated="1048576"><table:table-cell table:number-columns-repeated="16384" office:value-type="float" office:value="1"/></table:table-row></table:table>)")}});
    std::stop_source stop;
    const auto cancelled = readWorkbook(Format::Ods, path, {stop.get_token(), [&](const Progress& p) {
        if (p.stageKey == "progress.sheets.rows" && p.done == 0) stop.request_stop();
    }});
    MT_EQ(cancelled.errorKey, "error.sheets.cancelled");
    const auto invalid = folder / L"span.ods";
    writeZip(invalid, {{"content.xml", odsContent({}, R"(<table:table table:name="A">
        <table:table-row><table:table-cell table:number-columns-spanned="2" table:number-columns-repeated="2"/></table:table-row></table:table>)")}});
    MT_EQ(readWorkbook(Format::Ods, invalid).errorKey, "error.sheets.invalid");
}

MT_TEST(html_tables_entities_optional_tags_and_spans) {
    const Folder folder;
    const auto path = folder / L"tables.html";
    writeText(path, R"(<!doctype html><meta charset="utf-8"><table id="main">
        <thead><tr><th colspan="2">Имя &amp; код</thead><tbody><tr><td rowspan="0">A<br>B<td>0001
        <tr><td><a href="https://example.invalid">One</a> Two<script>ignored</script></tbody></table>
        <table hidden><caption>Other</caption><tr><td>&lt;b&gt;<table><tr><td>Nested</td></tr></table></tr></table>)");
    const auto result = readWorkbook(Format::Html, path);
    MT_CHECK(result);
    MT_EQ(result.value.size(), 3u);
    const auto& sheet = result.value.front();
    MT_EQ(sheet.name, "main");
    MT_EQ(sheet.headerRows, 1u);
    MT_EQ(sheet.rows, (mt::data::Table{{"Имя & код"}, {"A\nB", "0001"}, {"", "One Two"}}));
    MT_EQ(sheet.merges, (std::vector<Merge>{{{0, 0}, {0, 1}}, {{1, 0}, {2, 0}}}));
    MT_EQ(result.value[1].name, "Other");
    MT_EQ(result.value[1].visibility, Visibility::Hidden);
    MT_EQ(result.value[1].rows[0][0], "<b>");
    MT_EQ(result.value[2].rows[0][0], "Nested");
}

MT_TEST(html_round_trip_preserves_text_and_header) {
    const Folder folder;
    const auto book = sample();
    const auto output = writeWorkbook(Format::Html, folder / L"sample.html", book);
    MT_CHECK(output);
    const auto result = readWorkbook(Format::Html, output.value);
    MT_CHECK(result);
    MT_EQ(result.value.size(), 2u);
    MT_EQ(result.value[0].rows, book[0].rows);
    MT_EQ(result.value[0].headerRows, 1u);
    MT_EQ(result.value[0].merges, book[0].merges);
    MT_EQ(result.value[1].visibility, Visibility::Hidden);
}

MT_TEST(sqlite_tables_round_trip_without_overwriting) {
    const Folder folder;
    const auto path = folder / L"База.sqlite";
    writeText(path, "original");
    auto book = sample();
    book[1].name = "Quoted \"table\"";
    const auto saved = writeSqlite(path, book);
    MT_CHECK(saved);
    MT_EQ(saved.value, folder / L"База (2).sqlite");
    MT_CHECK(has(saved, "notice.sheets.merge_layout"));
    MT_CHECK(has(saved, "notice.sheets.visibility"));
    const auto names = listSqliteTables(saved.value);
    MT_CHECK(names);
    MT_EQ(names.value, (std::vector<std::string>{book[1].name, book[0].name}));
    const auto table = readSqliteTable(saved.value, book[0].name);
    MT_CHECK(table);
    MT_EQ(table.value.rows, book[0].rows);
    MT_EQ(table.value.numbers, (std::vector<Address>{{1, 1}}));
    const auto all = readSqlite(saved.value);
    MT_CHECK(all);
    MT_EQ(all.value.size(), 2u);
    MT_EQ(all.value[0].rows, book[1].rows);
    MT_EQ(all.value[1].rows, book[0].rows);
    MT_EQ(readSqliteTable(saved.value, R"(missing"; DROP TABLE "Смета";--)").errorKey, "error.sheets.sqlite_table");
    const auto previous = mt::formats::readFileBytes(path, 16);
    MT_CHECK(previous);
    MT_EQ(mt::formats::asText(*previous), "original");
    MT_EQ(std::distance(std::filesystem::directory_iterator(folder.path()), std::filesystem::directory_iterator{}), 2);
}

MT_TEST(sqlite_reads_null_blob_large_integer_and_omits_views) {
    const Folder folder;
    const auto path = folder / L"read.sqlite";
    createSqliteFixture(path, "CREATE TABLE data (x, y, z, t); INSERT INTO data VALUES "
        "(NULL, x'00FF', 9223372036854775807, '00023'); CREATE VIEW v AS SELECT * FROM data;");
    const auto original = mt::formats::readFileBytes(path, 1u << 20);
    MT_CHECK(original);
    const auto tables = readSqlite(path);
    MT_CHECK(tables);
    MT_EQ(tables.value.size(), 1u);
    MT_EQ(tables.value[0].rows, (mt::data::Table{{"x", "y", "z", "t"}, {"", "0x00FF", "9223372036854775807", "00023"}}));
    MT_CHECK(has(tables, "notice.sheets.sqlite_blob"));
    MT_CHECK(has(tables, "notice.sheets.sqlite_null"));
    MT_EQ(readSqliteTable(path, "v").errorKey, "error.sheets.sqlite_table");
    const auto after = mt::formats::readFileBytes(path, 1u << 20);
    MT_CHECK(after);
    MT_EQ(*after, *original);
}

MT_TEST(sheet_to_document_and_separate_tables) {
    auto book = sample();
    book[0].rows[0].resize(8);
    book[0].merges.push_back({{2, 6}, {4, 7}});
    book[0].rows[2].resize(6);
    book[0].rows[2].push_back("Блок");
    const auto tables = sheetsToTables(book);
    MT_CHECK(tables);
    MT_EQ(tables.value.size(), 2u);
    MT_EQ(tables.value[0].size(), 5u);
    MT_EQ(tables.value[0][4].size(), 8u);
    MT_EQ(tables.value[1], book[1].rows);
    MT_CHECK(has(tables, "notice.sheets.merge_layout"));
    const auto doc = sheetToDocument(book[0]);
    MT_CHECK(doc);
    MT_CHECK(doc.value.page.heightPt > doc.value.page.widthPt);
    MT_EQ(doc.value.title, "Смета");
    const auto& table = doc.value.blocks.front();
    MT_EQ(table.kind, mt::documents::Block::Kind::Table);
    MT_CHECK(table.rows[0].header && !table.rows[1].header);
    MT_EQ(table.rows[2].cells[0].columns, 2);
    MT_EQ(table.rows[2].cells.back().rows, 3);
}

MT_TEST(cancelled_writes_leave_no_output_or_temporary_files) {
    const Folder folder;
    const auto book = sample();
    for (const auto format : {Format::Xlsx, Format::Ods, Format::Html}) {
        std::stop_source stop;
        const auto result = writeWorkbook(format, folder / L"file", book, {stop.get_token(), [&](const Progress& p) {
            if (p.stageKey == "progress.sheets.rows") stop.request_stop();
        }});
        MT_EQ(result.errorKey, "error.sheets.cancelled");
    }
    std::stop_source stop;
    auto result = writeSqlite(folder / L"file.db", book, {stop.get_token(), [&](const Progress& p) {
        if (p.stageKey == "progress.sheets.bytes") stop.request_stop();
    }});
    MT_EQ(result.errorKey, "error.sheets.cancelled");
    MT_CHECK(std::filesystem::is_empty(folder.path()));
}

MT_TEST(wide_sheets_print_on_landscape_pages_without_empty_columns) {
    Workbook book(1);
    book[0].name = "Wide";
    std::vector<std::string> row(16, "Column title");
    row.resize(400);
    book[0].rows = {row, {"1.00", "00023", "7,5"}, {}, {}};
    const auto doc = sheetToDocument(book[0]);
    MT_CHECK(doc);
    const auto& table = doc.value.blocks.front();
    MT_CHECK(doc.value.page.widthPt > doc.value.page.heightPt);
    MT_EQ(table.columnsPt.size(), 16u);
    MT_EQ(table.rows.size(), 2u);
    double total = 0;
    for (const auto width : table.columnsPt) total += width;
    MT_CHECK(total <= doc.value.page.widthPt - doc.value.page.leftPt - doc.value.page.rightPt + 0.5);
    MT_CHECK(table.rows[1].cells[0].blocks[0].align == mt::documents::Align::End);
    MT_CHECK(table.rows[1].cells[1].blocks[0].align != mt::documents::Align::End);
    MT_CHECK(table.rows[1].cells[2].blocks[0].align == mt::documents::Align::End);
}
