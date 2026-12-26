#include "data/data.h"
#include "test.h"

#include <chrono>
#include <iostream>
#include <algorithm>
#include <limits>

namespace {

using namespace mt::data;

bool notice(const auto& result, std::string_view key) {
    return std::ranges::any_of(result.notices, [key](const Notice& item) { return item.key == key; });
}

template<class T>
const T* as(const Value& value) { return std::get_if<T>(&value.data); }

void sameValue(Format format, std::string_view input) {
    const auto value = readValue(format, input);
    MT_CHECK(value);
    if (!value) return;
    const auto written = writeValue(format, value.value);
    MT_CHECK(written);
    if (written) {
        const auto parsed = readValue(format, written.value);
        MT_CHECK(parsed);
        MT_EQ(parsed.value, value.value);
    }
}

}

MT_TEST(data_json_preserves_number_spelling_and_key_order) {
    const auto input = "{\"z\": 1234567890000000000000000000049, \"a\": -0, \"m\": 1.200E+004}";
    const auto parsed = readValue(Format::Json, input);
    MT_CHECK(parsed);
    const auto written = writeValue(Format::Json, parsed.value);
    MT_CHECK(written);
    MT_EQ(written.value, std::string(input) + '\n');
}

MT_TEST(data_json_unicode_and_invalid_inputs) {
    sameValue(Format::Json, "{\"\\uD83D\\uDE00\":\"Привет\\u0000\\n\"}");
    for (const auto invalid : {"[01]", "[1e]", "[1,]", "true false", "\"\\uDC00\"", "\"\\uD800x\"", "{a: 2}"}) {
        MT_EQ(readValue(Format::Json, invalid).errorKey, "error.data.syntax");
    }
    MT_EQ(readValue(Format::Json, "{\"a\":1,\"\\u0061\":2}").errorKey, "error.data.duplicate_key");
    MT_EQ(readValue(Format::Json, "\"\xc0\x80\"").errorKey, "error.data.encoding");
    MT_EQ(readValue(Format::Json, "\"\xe2\x82\"").errorKey, "error.data.encoding");
}

MT_TEST(data_size_depth_and_cancel) {
    const std::string oversized(maxBytes + 1, ' ');
    MT_EQ(readValue(Format::Json, oversized).errorKey, "error.data.limit");
    MT_EQ(readTable(TableFormat::Csv, oversized).errorKey, "error.data.limit");
    const auto deep = std::string(maxDepth, '[') + "1" + std::string(maxDepth, ']');
    MT_EQ(readValue(Format::Json, deep).errorKey, "error.data.depth");
    Value invalid{Number{"99x"}};
    MT_EQ(writeValue(Format::Json, invalid).errorKey, "error.data.syntax");
    std::stop_source cancelled;
    cancelled.request_stop();
    MT_EQ(convertValue(Format::Json, Format::Yaml, "{}", cancelled.get_token()).errorKey, "error.data.cancelled");
    MT_EQ(writeTable(TableFormat::Tsv, {}, {}, cancelled.get_token()).errorKey, "error.data.cancelled");
    MT_EQ(readSubtitles(SubtitleFormat::Srt, "", cancelled.get_token()).errorKey, "error.data.cancelled");
}

MT_TEST(data_yaml_block_flow_quotes_and_comments) {
    const auto parsed = readValue(Format::Yaml,
        "--- # document\nlist:\n- name: 'it''s fine'\n  flag: TRUE\n- {name: \"#тест\", flag: false}\n"
        "literal: |-\n  first\n  second\nfolded: >\n  first\n  second\n\n  third\n"
        "keep: |+\n  one\n\nurl: https://example.test/a#frag\n...\n");
    MT_CHECK(parsed);
    MT_CHECK(notice(parsed, "notice.data.metadata_loss"));
    const auto json = writeValue(Format::Json, parsed.value);
    MT_CHECK(json);
    MT_EQ(json.value,
          "{\"list\": [{\"name\": \"it's fine\", \"flag\": true}, {\"name\": \"#тест\", \"flag\": false}], "
          "\"literal\": \"first\\nsecond\", \"folded\": \"first second\\nthird\\n\", \"keep\": \"one\\n\\n\", "
          "\"url\": \"https://example.test/a#frag\"}\n");
    sameValue(Format::Yaml, "{\n x: [10, -0.5, .inf, +.50],\n y: 'a''b',\n}");
    sameValue(Format::Yaml, "x:\n  - - first\n    - second\n  - [3,\n     {a: 4},\n     5] # end\nz: 6");
}

MT_TEST(data_yaml_anchors_and_duplicates_are_errors) {
    for (const auto invalid : {"key: &object {a: 1}", "- *object", "{key: &x 3}", "&x: 42", "base:\n  <<: {x: y}"}) {
        MT_EQ(readValue(Format::Yaml, invalid).errorKey, "error.data.yaml_anchor");
    }
    MT_EQ(readValue(Format::Yaml, "a: 1\na: 2\n").errorKey, "error.data.duplicate_key");
    MT_EQ(readValue(Format::Yaml, "{a: 1, a: 2}").errorKey, "error.data.duplicate_key");
}

MT_TEST(data_yaml_number_conversion_reports_spelling_and_type) {
    const auto result = convertValue(Format::Yaml, Format::Json, "[ +.50, 0007, 0xFF, .Inf, 1. ]");
    MT_CHECK(result);
    MT_CHECK(notice(result, "notice.data.number_spelling"));
    MT_CHECK(notice(result, "notice.data.type_loss"));
    MT_EQ(result.value, "[0.50, 7, \"0xFF\", \".Inf\", 1.0]\n");
}

MT_TEST(data_toml_dotted_sections_arrays_and_temporals) {
    const auto input =
        "title = 'example'\n'long number' = 1234567890_1234567890_1234567890\n"
        "release = 2024-02-29 23:20:50.52+03:00\nclock = 07:32:00\n"
        "[database]\nsettings.enabled=true\nports = [8000,\n 8001, # comment\n]\n"
        "mixed = {y = 0xDEAD_BEEF, x = [+inf, -nan]}\n"
        "[[program.entry]]\nname = 'first'\n[program.entry.options]\npresent=true\n"
        "[[program.entry]]\nname = 'second'\n";
    sameValue(Format::Toml, input);
    const auto json = convertValue(Format::Toml, Format::Json, input);
    MT_CHECK(json);
    MT_CHECK(notice(json, "notice.data.metadata_loss"));
    MT_CHECK(notice(json, "notice.data.type_loss"));
    MT_CHECK(notice(json, "notice.data.number_spelling"));
    MT_CHECK(json.value.find("123456789012345678901234567890") != json.value.npos);
    MT_CHECK(json.value.find("2024-02-29 23:20:50.52+03:00") != json.value.npos);
    MT_CHECK(json.value.find("\"entry\": [{\"name\": \"first\", \"options\": {\"present\": true}}, {\"name\": \"second\"}]") != json.value.npos);
}

MT_TEST(data_toml_multiline_and_invalid_documents) {
    sameValue(Format::Toml, "text = \"\"\"\nhello \\\n world\n\"\"\"\nraw = '''\nC:\\test\n'''\n");
    sameValue(Format::Toml, "x={a=[1,\n2]}\n");
    for (const auto invalid : {"x=01", "x=2023-02-29", "x=1__2", "x={a=1,}", "x={a=1,\nb=2}", "x=+0x10", "x=+-1"}) {
        MT_EQ(readValue(Format::Toml, invalid).errorKey, "error.data.syntax");
    }
    MT_EQ(readValue(Format::Toml, "a.b=1\n[a]\nc=2\n").errorKey, "error.data.duplicate_key");
    MT_EQ(readValue(Format::Toml, "a={b=1}\na.c=2\n").errorKey, "error.data.duplicate_key");
    MT_EQ(readValue(Format::Toml, "[a]\nx=1\n[a]\ny=2").errorKey, "error.data.duplicate_key");
}

MT_TEST(data_toml_yaml_convert_non_decimal_numbers_as_numbers) {
    const auto yaml = convertValue(Format::Toml, Format::Yaml, "a=0xAB_CD\nb=-inf\nc=nan\n");
    MT_CHECK(yaml);
    MT_CHECK(notice(yaml, "notice.data.number_spelling"));
    MT_CHECK(!notice(yaml, "notice.data.type_loss"));
    MT_EQ(yaml.value, "{\"a\": 0xABCD, \"b\": -.inf, \"c\": .nan}\n");
    const auto toml = convertValue(Format::Yaml, Format::Toml, yaml.value);
    MT_CHECK(toml);
    MT_EQ(toml.value, "\"a\" = 0xABCD\n\"b\" = -inf\n\"c\" = nan\n");
}

MT_TEST(data_writes_and_reads_every_format_pair) {
    const auto value = readValue(Format::Json, "{\"global\":\"001\",\"section\":{\"date\":\"2026-12-24\"}}");
    MT_CHECK(value);
    for (const auto source : {Format::Json, Format::Yaml, Format::Toml, Format::Ini, Format::Xml}) {
        const auto serialized = writeValue(source, value.value);
        MT_CHECK(serialized);
        for (const auto target : {Format::Json, Format::Yaml, Format::Toml, Format::Ini, Format::Xml}) {
            const auto converted = convertValue(source, target, serialized.value);
            MT_CHECK(converted);
            const auto parsed = readValue(target, converted.value);
            MT_CHECK(parsed);
            MT_EQ(parsed.value, value.value);
        }
    }
}

MT_TEST(data_toml_and_ini_report_unrepresentable_types) {
    const auto toml = convertValue(Format::Json, Format::Toml, "[null]");
    MT_CHECK(toml);
    MT_CHECK(notice(toml, "notice.data.type_loss"));
    MT_CHECK(notice(toml, "notice.data.root_wrapped"));
    MT_EQ(toml.value, "\"value\" = [\"null\"]\n");

    const auto ini = convertValue(Format::Json, Format::Ini,
                                  "{\"part\": {\"nested\": [1,2], \"line\":\"a\\nb\"}, \"global\": true}");
    MT_CHECK(ini);
    MT_CHECK(notice(ini, "notice.data.type_loss"));
    MT_CHECK(notice(ini, "notice.data.structure_loss"));
    MT_CHECK(notice(ini, "notice.data.ini_quoted"));
    MT_CHECK(notice(ini, "notice.data.order_loss"));
    MT_EQ(ini.value, "global=true\n[part]\nnested=[1, 2]\nline=\"a\\nb\"\n");
}

MT_TEST(data_ini_keeps_strings_and_section_order) {
    sameValue(Format::Ini, "# note\nid=00021\nname=тест;value#still-text\n[empty]\n[last]\ndate=2026-12-24\n");
    MT_EQ(readValue(Format::Ini, "[a]\nx=y\n[a]\nx=z").errorKey, "error.data.duplicate_key");
    MT_EQ(convertValue(Format::Json, Format::Ini, "{\"bad=key\":\"x\"}").errorKey, "error.data.representation");
}

MT_TEST(data_xml_native_mixed_content_and_unicode) {
    const auto input = "<?xml version=\"1.0\"?><запись b=\"&lt;&#10;\" a=\"x\">hello<![CDATA[<&]]>"
                       "<item/>world&#x1F604;<!-- dropped --><item>again</item></запись>";
    sameValue(Format::Xml, input);
    const auto result = convertValue(Format::Xml, Format::Json, input);
    MT_CHECK(result);
    MT_CHECK(notice(result, "notice.data.metadata_loss"));
    MT_CHECK(result.value.find("\"$attributes\": {\"b\": \"<\\n\", \"a\": \"x\"}") != result.value.npos);
    MT_CHECK(result.value.find("\"$children\": [\"hello<&\", {\"$name\": \"item\"") != result.value.npos);
}

MT_TEST(data_xml_typed_conversion_retains_keys_and_values) {
    const auto original = readValue(Format::Json,
        "{\"a b\\nx\": [true, null, 100000000000000000000000000000001], \"a\": \"hello\\r\\n&<>\"}");
    const auto xml = writeValue(Format::Xml, original.value);
    MT_CHECK(original);
    MT_CHECK(xml);
    MT_CHECK(xml.value.find("key=\"a b&#10;x\"") != xml.value.npos);
    const auto back = readValue(Format::Xml, xml.value);
    MT_CHECK(back);
    MT_EQ(back.value, original.value);
    sameValue(Format::Xml, "<?mt-data version=\"1\"?><value type=\"toml-number\">0xAB_CD</value>");
}

MT_TEST(data_xml_never_resolves_entities_and_checks_structure) {
    for (const auto input : {"<!DOCTYPE a SYSTEM \"local.dtd\"><a/>",
                             "<!DOCTYPE a [<!ENTITY x SYSTEM \"file:///sample.txt\">]><a>&x;</a>",
                             "<a>&missing;</a>", "<a>&#xD800;</a>"}) {
        MT_EQ(readValue(Format::Xml, input).errorKey, "error.data.xml_entity");
    }
    for (const auto bad : {"<a><b></a>", "<a a='1'b='2'/>", "<a>]]></a>", "<a/><b/>", "<a><!-- x--y --></a>"}) {
        MT_EQ(readValue(Format::Xml, bad).errorKey, "error.data.syntax");
    }
    MT_EQ(readValue(Format::Xml, "<a x='1' x='2'/>").errorKey, "error.data.duplicate_key");
    MT_EQ(readValue(Format::Xml, "<a>\x01</a>").errorKey, "error.data.xml_character");
    MT_EQ(convertValue(Format::Json, Format::Xml, "\"\\u0000\"").errorKey, "error.data.representation");
}

MT_TEST(data_csv_detects_dialect_and_keeps_lexemes) {
    const auto table = readTable(TableFormat::Csv,
        "\xef\xbb\xbfid;date;number;expr\r\n000123;2026-12-24;12345678901234567890123;=1+2\r\n"
        "000124;01.02.03;0000;\"one;two \"\"three\"\"\r\nfour\"\r\n");
    MT_CHECK(table);
    MT_EQ(table.value.dialect.delimiter, ';');
    MT_EQ(table.value.dialect.quote, '"');
    const Table expected{{"id", "date", "number", "expr"}, {"000123", "2026-12-24", "12345678901234567890123", "=1+2"},
                         {"000124", "01.02.03", "0000", "one;two \"three\"\r\nfour"}};
    MT_EQ(table.value.rows, expected);
    const auto encoded = writeTable(TableFormat::Csv, expected, table.value.dialect);
    MT_CHECK(encoded);
    MT_EQ(readTable(TableFormat::Csv, encoded.value, table.value.dialect).value.rows, expected);
}

MT_TEST(data_tsv_and_single_quote_csv_round_trip) {
    const auto tsv = readTable(TableFormat::Tsv, "a\tb\t\r\na\t\"first\tsecond\"\t000\n");
    const Table expected{{"a", "b", ""}, {"a", "first\tsecond", "000"}};
    MT_CHECK(tsv);
    MT_EQ(tsv.value.rows, expected);
    const auto csv = readTable(TableFormat::Csv, "a|b\n'one|two'|'it''s fine'\n");
    MT_CHECK(csv);
    MT_EQ(csv.value.dialect.delimiter, '|');
    MT_EQ(csv.value.dialect.quote, '\'');
    const Table pipes{{"a", "b"}, {"one|two", "it's fine"}};
    MT_EQ(csv.value.rows, pipes);
    const auto written = writeTable(TableFormat::Csv, {{"", ""}, {""}, {"x", ""}});
    MT_CHECK(written);
    MT_EQ(readTable(TableFormat::Csv, written.value).value.rows, (Table{{"", ""}, {""}, {"x", ""}}));
    MT_EQ(readTable(TableFormat::Csv, "\"unclosed", {',', '"'}).errorKey, "error.data.table_quote");
    MT_EQ(readTable(TableFormat::Csv, "\"value\"junk", {',', '"'}).value.rows, (Table{{"valuejunk"}}));
    MT_EQ(readTable(TableFormat::Csv, "Молоко;89,90\nХлеб;45,50\n").value.rows, (Table{{"Молоко", "89,90"}, {"Хлеб", "45,50"}}));
    MT_EQ(readTable(TableFormat::Csv, "Цена, руб;Вес, кг\n10,50;1,25\n").value.rows, (Table{{"Цена, руб", "Вес, кг"}, {"10,50", "1,25"}}));
}

MT_TEST(data_objects_table_preserves_text_and_reports_gaps) {
    const auto data = readValue(Format::Json, "[{\"b\":\"0012\",\"a\":\"2026-01-01\"},{\"a\":10000000000000000000,\"c\":{\"x\":true}}]");
    const auto table = objectsToTable(data.value);
    MT_CHECK(table);
    MT_CHECK(notice(table, "notice.data.type_loss"));
    MT_CHECK(notice(table, "notice.data.structure_loss"));
    MT_CHECK(notice(table, "notice.data.missing_cell"));
    MT_EQ(table.value, (Table{{"b", "a", "c"}, {"0012", "2026-01-01", ""}, {"", "10000000000000000000", "{\"x\": true}"}}));
    const auto back = tableToObjects(table.value);
    MT_CHECK(back);
    const auto saved = writeValue(Format::Json, back.value);
    MT_CHECK(saved.value.find("\"a\": \"10000000000000000000\"") != saved.value.npos);
    MT_EQ(tableToObjects({{"a", "a"}, {"b", "c"}}).errorKey, "error.data.duplicate_key");
    MT_EQ(tableToObjects({{"a", "b"}, {"c"}}).errorKey, "error.data.table_shape");
}

MT_TEST(data_table_split_and_merge_on_both_axes) {
    const Table table{{"a", "b"}, {"001", "test"}, {"2026-01-01", ""}};
    for (const auto axis : {TableAxis::Rows, TableAxis::Columns}) {
        const auto parts = splitTable(table, axis, 1);
        MT_CHECK(parts);
        const auto merged = mergeTables(parts.value.first, parts.value.second, axis);
        MT_CHECK(merged);
        MT_EQ(merged.value, table);
    }
    const auto empty = splitTable(table, TableAxis::Columns, 0);
    MT_EQ(mergeTables(empty.value.first, empty.value.second, TableAxis::Columns).value, table);
    MT_EQ(splitTable(table, TableAxis::Columns, 3).errorKey, "error.data.table_shape");
    MT_EQ(mergeTables(table, {{"x"}}, TableAxis::Rows).errorKey, "error.data.table_shape");
    MT_EQ(mergeTables(table, {{"x"}}, TableAxis::Columns).errorKey, "error.data.table_shape");
}

MT_TEST(data_subtitle_srt_sbv_and_vtt_round_trip) {
    const auto srt = readSubtitles(SubtitleFormat::Srt, "7\r\n01:01:02,312 --> 01:02:03,450\r\nПривет\r\nworld\r\n");
    MT_CHECK(srt);
    if (!srt || srt.value.cues.empty()) return;
    MT_EQ(srt.value.cues[0].startMs, 3662312);
    MT_EQ(srt.value.cues[0].text, "Привет\nworld");
    const auto saved = writeSubtitles(SubtitleFormat::Srt, srt.value);
    MT_EQ(saved.value, "7\n01:01:02,312 --> 01:02:03,450\nПривет\nworld\n\n");
    const auto sbv = writeSubtitles(SubtitleFormat::Sbv, srt.value);
    MT_CHECK(sbv);
    MT_EQ(sbv.value, "1:01:02.312,1:02:03.450\nПривет\nworld\n\n");
    const auto loaded = readSubtitles(SubtitleFormat::Sbv, sbv.value);
    MT_CHECK(loaded);
    const auto vtt = writeSubtitles(SubtitleFormat::Vtt, loaded.value);
    MT_CHECK(vtt);
    MT_EQ(vtt.value, "WEBVTT\n\n01:01:02.312 --> 01:02:03.450\nПривет\nworld\n\n");
}

MT_TEST(data_webvtt_preserves_styling_and_reports_loss) {
    const std::string_view input = "WEBVTT title\n\nSTYLE\n::cue { color: red }\n\ncue-one\n"
                                   "00:01.210 --> 00:02.420 line:50%\n<v Lena><b>Hello</b> &amp; <i>world</i>\n\n";
    const auto vtt = readSubtitles(SubtitleFormat::Vtt, input);
    MT_CHECK(vtt);
    const auto output = writeSubtitles(SubtitleFormat::Vtt, vtt.value);
    MT_CHECK(output);
    MT_CHECK(output.value.find("STYLE\n::cue { color: red }\n\ncue-one") != output.value.npos);
    MT_CHECK(output.value.find("line:50%") != output.value.npos);
    MT_CHECK(output.value.find("<v Lena><b>Hello</b> &amp; <i>world</i>") != output.value.npos);
    const auto sbv = writeSubtitles(SubtitleFormat::Sbv, vtt.value);
    MT_CHECK(sbv);
    MT_CHECK(notice(sbv, "notice.data.subtitle_style"));
    MT_CHECK(notice(sbv, "notice.data.metadata_loss"));
    MT_EQ(sbv.value, "0:00:01.210,0:00:02.420\nHello & world\n\n");
}

MT_TEST(data_ass_preserves_style_and_decodes_dialogue) {
    const auto ass = readSubtitles(SubtitleFormat::Ass,
        "[Script Info]\nScriptType: v4.00+\n[V4+ Styles]\nStyle: Test,Arial\n[Events]\n"
        "Format: Start, End, Layer, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
        "Dialogue: 0:00:01.23,0:00:02.34,0,Test,Speaker,0,0,0,,{\\i1}one, two\\N{\\p1}m 0 0{\\p0}three\n");
    MT_CHECK(ass);
    if (!ass || ass.value.cues.empty()) return;
    MT_EQ(ass.value.cues[0].text, "one, two\nthree");
    const auto same = writeSubtitles(SubtitleFormat::Ass, ass.value);
    MT_CHECK(same);
    MT_CHECK(same.value.find("Style: Test,Arial\n") != same.value.npos);
    MT_CHECK(same.value.find("{\\i1}one, two\\N{\\p1}m 0 0{\\p0}three") != same.value.npos);
    MT_CHECK(readSubtitles(SubtitleFormat::Ass, same.value));
    const auto sbv = writeSubtitles(SubtitleFormat::Sbv, ass.value);
    MT_CHECK(sbv);
    MT_CHECK(notice(sbv, "notice.data.subtitle_style"));
    MT_EQ(sbv.value, "0:00:01.230,0:00:02.340\none, two\nthree\n\n");
}

MT_TEST(data_ass_quantization_reports_millisecond_loss) {
    const auto cue = readSubtitles(SubtitleFormat::Sbv, "0:00:01.231,0:00:01.232\nx\n");
    const auto ass = writeSubtitles(SubtitleFormat::Ass, cue.value);
    MT_CHECK(ass);
    MT_CHECK(notice(ass, "notice.data.subtitle_precision"));
    MT_CHECK(ass.value.find("0:00:01.23,0:00:01.24") != ass.value.npos);
}

MT_TEST(data_retime_clamps_negative_cues_and_checks_bounds) {
    const auto parsed = readSubtitles(SubtitleFormat::Sbv, "0:00:00.500,0:00:01.500\nx\n\n0:00:02.000,0:00:03.000\ny\n");
    MT_CHECK(parsed);
    const auto shifted = shiftSubtitles(parsed.value, -2200);
    MT_CHECK(shifted);
    MT_CHECK(notice(shifted, "notice.data.subtitle_clipped"));
    MT_CHECK(notice(shifted, "notice.data.subtitle_dropped"));
    MT_EQ(shifted.value.cues.size(), 1u);
    if (!shifted.value.cues.empty()) {
        MT_EQ(shifted.value.cues[0].startMs, 0);
        MT_EQ(shifted.value.cues[0].endMs, 800);
    }
    const auto stretched = stretchSubtitles(parsed.value, 2.0, 500);
    MT_CHECK(stretched);
    if (!stretched.value.cues.empty()) MT_EQ(stretched.value.cues[0].endMs, 2500);
    MT_EQ(shiftSubtitles(parsed.value, std::numeric_limits<std::int64_t>::max()).errorKey, "error.data.subtitle_time");
    MT_EQ(stretchSubtitles(parsed.value, std::numeric_limits<double>::quiet_NaN()).errorKey, "error.data.subtitle_time");
    MT_EQ(stretchSubtitles(parsed.value, 0).errorKey, "error.data.subtitle_time");
}

MT_TEST(data_subtitles_reject_invalid_and_injected_timing) {
    MT_EQ(readSubtitles(SubtitleFormat::Srt, "1\n00:60:00,000 --> 01:01:00,000\nx").errorKey, "error.data.subtitle_time");
    MT_EQ(readSubtitles(SubtitleFormat::Sbv, "1:00:00.000,0:00:01.000\nx").errorKey, "error.data.subtitle_time");
    MT_EQ(readSubtitles(SubtitleFormat::Vtt, "00:00.000 --> 00:01.000\nx").errorKey, "error.data.subtitle_syntax");
    const Subtitles injected{SubtitleFormat::Vtt, {{0, 1, "x", "bad\nid", {}, {}}}, {}};
    MT_EQ(writeSubtitles(SubtitleFormat::Vtt, injected).errorKey, "error.data.subtitle_syntax");
}

MT_TEST(data_table_checks_large_counts_and_output_amplification) {
    Table table(60000, Row(2));
    table.front()[0] = std::string(10000, 'x');
    table.front()[1] = "other";
    MT_EQ(tableToObjects(table).errorKey, "error.data.limit");
    const auto input = std::string(maxItems, ',');
    MT_EQ(readTable(TableFormat::Csv, input, {',', '"'}).errorKey, "error.data.limit");
}

MT_TEST(data_a_table_of_a_million_cells_stays_quick) {
    std::string csv = "id,name,city,amount,note\r\n";
    for (int row = 0; row < 200000; ++row) csv += std::to_string(row) + ",Иван Петров,\"Москва, центр\",00" + std::to_string(row % 100) + ",a\"\"b\r\n";
    const auto start = std::chrono::steady_clock::now();
    const auto table = readTable(TableFormat::Csv, csv);
    MT_CHECK(table);
    MT_EQ(table.value.rows.size(), std::size_t{200001});
    const auto objects = tableToObjects(table.value.rows);
    MT_CHECK(objects);
    const auto json = writeValue(Format::Json, objects.value);
    MT_CHECK(json);
    const auto parsed = readValue(Format::Json, json.value);
    MT_CHECK(parsed);
    const auto yaml = writeValue(Format::Yaml, parsed.value);
    MT_CHECK(yaml);
    MT_CHECK(readValue(Format::Yaml, yaml.value).value == parsed.value);
    MT_CHECK(objectsToTable(parsed.value).value == table.value.rows);
    const auto spent = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    std::cout << "SPEED million cells there and back " << spent << " ms\n";
    MT_CHECK(spent < 15000);
}
