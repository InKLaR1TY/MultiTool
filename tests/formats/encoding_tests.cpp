#include "formats/encoding.h"

#include "support.h"

#include <cstdio>

using namespace mt::formats;
using namespace mt::formats::test;

namespace {

constexpr Encoding single[]{Encoding::Windows1251, Encoding::Cp866, Encoding::Koi8R};

Bytes encoded(std::string_view text, Encoding encoding) {
    const EncodedText result = ok(encodeText(text, encoding));
    MT_EQ(result.unrepresentableCount, 0u);
    return result.bytes;
}

bool detects(std::string_view text, Encoding encoding) {
    const Bytes bytes = encoded(text, encoding);
    const DetectedEncoding found = detectEncoding(bytes);
    const bool same = ok(decodeText(bytes, found.encoding)).utf8 == text;
    if (!same) {
        std::cerr << text << " as " << encodingName(encoding) << " detected as " << encodingName(found.encoding) << ' '
            << found.confidence << '\n';
    }
    return same;
}

}

MT_TEST(encoding_tables_match_windows) {
    const Bytes high = [] {
        Bytes bytes;
        for (unsigned value = 0x80; value < 0x100; ++value) bytes.push_back(static_cast<std::uint8_t>(value));
        return bytes;
    }();
    for (const Encoding encoding : {Encoding::Windows1251, Encoding::Cp866, Encoding::Koi8R, Encoding::Windows1252, Encoding::Cp437}) {
        const std::string text = ok(decodeText(high, encoding)).utf8;
        MT_CHECK(ok(encodeText(text, encoding)).bytes == high);
        MT_CHECK(encodingFromName(encodingName(encoding)) == encoding);
    }
    MT_EQ(asText(encoded("Привет", Encoding::Windows1251)), "\xCF\xF0\xE8\xE2\xE5\xF2");
    MT_EQ(asText(encoded("Привет", Encoding::Cp866)), "\x8F\xE0\xA8\xA2\xA5\xE2");
    MT_EQ(asText(encoded("Привет", Encoding::Koi8R)), "\xF0\xD2\xC9\xD7\xC5\xD4");
    MT_EQ(asText(encoded("№ё€", Encoding::Windows1251)), "\xB9\xB8\x88");
    MT_CHECK(encodingFromName("Windows-1251") == Encoding::Windows1251);
    MT_CHECK(!encodingFromName("shift_jis"));
}

MT_TEST(encoding_detects_short_russian) {
    unsigned total = 0;
    unsigned right = 0;
    for (const std::string_view text : {"Привет", "Привет, мир!", "ПРИВЕТ", "Да", "Нет", "Имя;Город;Сумма", "Итого", "№ 5", "Счёт № 12 от 05.03.2026",
        "Фамилия", "Москва", "ООО «Ромашка»", "Цена 100 руб.", "Инструкция", "файл", "отчет", "Объём продаж", "ГОСТ 2.105", "Дата",
        "Клиент\tТелефон\tАдрес", "Съешь ещё этих мягких французских булок", "ул. Ленина, д. 5", "Total: 15 руб.", "1. Введение",
        "Без названия", "Новая папка", "документ", "ФИО", "Щука", "январь", "Санкт-Петербург", "кг", "шт"}) {
        for (const Encoding encoding : single) {
            if (ok(encodeText(text, encoding)).unrepresentableCount) continue;
            ++total;
            right += detects(text, encoding);
        }
    }
    std::printf("INFO short Russian strings detected: %u of %u\n", right, total);
    MT_CHECK(right * 100 >= total * 97);
}

MT_TEST(encoding_detects_long_and_western) {
    const std::string text = "Программа открывает файл и показывает таблицу. Если строка пуста, она пропускается.\r\n"
        "Table of contents: файл №1 и файл №2.\r\n";
    for (const Encoding encoding : single) {
        if (encoding == Encoding::Koi8R) continue;
        const DetectedEncoding found = detectEncoding(encoded(text, encoding));
        MT_CHECK(found.encoding == encoding);
        MT_CHECK(found.confidence > 0.95);
    }
    MT_CHECK(detects("┌────────┐\r\n│ Привет │\r\n└────────┘\r\n", Encoding::Cp866));
    for (const std::string_view western : {"Übergröße für Schüler", "café", "déjà vu, naïve façade", "El Niño está aquí", "He said “yes” – don’t",
        "Price: €100 for the “large” one", "Straße"}) {
        MT_CHECK(detects(western, Encoding::Windows1252));
    }
}

MT_TEST(encoding_detects_unicode) {
    DetectedEncoding found = detectEncoding(asBytes("plain ascii"));
    MT_CHECK(found.encoding == Encoding::Utf8 && found.ascii && found.confidence == 1);
    found = detectEncoding(asBytes("да"));
    MT_CHECK(found.encoding == Encoding::Utf8 && !found.bom && found.confidence > 0.9);
    found = detectEncoding(asBytes("\xEF\xBB\xBFx"));
    MT_CHECK(found.encoding == Encoding::Utf8 && found.bom);
    MT_CHECK(detectEncoding({}).encoding == Encoding::Utf8);
    for (const Encoding encoding : {Encoding::Utf16Le, Encoding::Utf16Be}) {
        for (const std::string_view text : {"Да", "Hello", "Имя;Город\r\nИван;Москва", "Цена — 5 №"}) {
            const Bytes plain = encoded(text, encoding);
            MT_CHECK(detectEncoding(plain).encoding == encoding);
            const Bytes marked = ok(encodeText(text, encoding, {.bom = true})).bytes;
            MT_CHECK(detectEncoding(marked).encoding == encoding && detectEncoding(marked).bom);
            MT_EQ(ok(decodeText(marked)).utf8, text);
        }
    }
    const std::string cut = "файл";
    MT_CHECK(detectEncoding(asBytes(cut).first(7)).encoding == Encoding::Utf8);
}

MT_TEST(encoding_reports_lost_characters) {
    const EncodedText result = ok(encodeText("a — б\nв 漢漢 😀", Encoding::Cp866));
    MT_EQ(asText(result.bytes), "a - \xA1\n\xA2 ?? ?");
    MT_EQ(result.unrepresentableCount, 4u);
    MT_EQ(result.unrepresentable.size(), 3u);
    MT_CHECK(result.unrepresentable[0].character == U'—' && result.unrepresentable[0].replacement == "-");
    MT_CHECK(result.unrepresentable[1].count == 2 && result.unrepresentable[1].firstLine == 2 && result.unrepresentable[1].firstColumn == 3);
    MT_CHECK(result.unrepresentable[2].character == U'😀');
    MT_EQ(asText(ok(encodeText("—", Encoding::Cp866, {.similarCharacters = false, .replacement = '#'})).bytes), "#");
    const DecodedText broken = ok(decodeText(asBytes("a\xFFz\xD0"), Encoding::Utf8));
    MT_EQ(broken.utf8, "a\xEF\xBF\xBDz\xEF\xBF\xBD");
    MT_EQ(broken.invalidSequences, 2u);
}

MT_TEST(encoding_streams_split_characters) {
    const std::string text = "Файл — 😀 конец\r\n";
    for (const Encoding encoding : {Encoding::Utf8, Encoding::Utf16Le, Encoding::Utf16Be}) {
        const Bytes bytes = ok(encodeText(text, encoding, {.bom = true})).bytes;
        TextDecoder decoder(encoding);
        std::string result;
        for (std::size_t index = 0; index < bytes.size(); ++index) decoder.append(ByteView(bytes).subspan(index, 1), result);
        decoder.finish(result);
        MT_EQ(result, text);
        MT_EQ(decoder.invalidSequences(), 0u);
        TextEncoder encoder(encoding, {.bom = true});
        Bytes output;
        for (const char& letter : text) encoder.append({&letter, 1}, output);
        encoder.finish(output);
        MT_CHECK(output == bytes);
    }
}

MT_TEST(encoding_line_endings) {
    const LineEndings mixed = countLineEndings("a\r\nb\nc\rd\r\n");
    MT_CHECK(mixed.crlf == 2 && mixed.lf == 1 && mixed.cr == 1 && mixed.mixed());
    MT_CHECK(mixed.dominant() == LineEnding::CrLf);
    MT_CHECK(countLineEndings("abc").dominant() == LineEnding::None);
    MT_EQ(withLineEndings("a\r\nb\nc\rd", LineEnding::Lf), "a\nb\nc\nd");
    MT_EQ(withLineEndings("a\r\nb\nc\rd", LineEnding::CrLf), "a\r\nb\r\nc\r\nd");
}

MT_TEST(fuzz_encoding) {
    Random random(2001);
    for (unsigned round = 0; round < fuzzRounds(30000); ++round) {
        Bytes bytes(random.below(120));
        const unsigned kind = random.below(3);
        for (auto& byte : bytes) {
            byte = static_cast<std::uint8_t>(kind == 0 ? random.next() : kind == 1 ? 0x80 + random.below(128) : random.below(8) ? random.below(128) : random.next());
        }
        const DetectedEncoding found = detectEncoding(bytes);
        MT_CHECK(found.confidence >= 0 && found.confidence <= 1);
        for (unsigned index = 0; index < 8; ++index) {
            const auto encoding = static_cast<Encoding>(index);
            const std::string text = ok(decodeText(bytes, encoding)).utf8;
            MT_EQ(ok(decodeText(asBytes(text), Encoding::Utf8)).invalidSequences, 0u);
            const Bytes utf16 = ok(encodeText(text, Encoding::Utf16Be, {.bom = true})).bytes;
            MT_EQ(ok(decodeText(utf16, Encoding::Utf16Be)).utf8, text);
        }
    }
}
