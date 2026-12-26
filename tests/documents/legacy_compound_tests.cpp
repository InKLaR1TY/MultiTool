#include "documents/compound.h"
#include "documents/legacy_read.h"

#include "legacy_fixture.h"

using namespace mt::documents;
using namespace documents_test;
using namespace documents_test::legacy;

namespace {

Bytes pattern(std::size_t length) {
    Bytes bytes(length);
    for (std::size_t i = 0; i < length; ++i) bytes[i] = static_cast<std::uint8_t>(i % 251);
    return bytes;
}

}

MT_TEST(legacy_compound_streams_v3_v4_and_difat) {
    const Folder folder;
    const auto small = pattern(773);
    for (const auto size : {512u, 4096u}) {
        const auto input = folder / (size == 512 ? L"v3.ole" : L"v4.ole");
        const auto large = pattern(size == 512 ? 8u << 20 : 8193u);
        const auto fixture = Compound(size).make({{u"Small", small}, {u"Large", large}, {u"Empty", {}}});
        if (size == 512) MT_CHECK(word32(fixture, 72) > 0);
        write(input, fixture);
        const auto file = CompoundFile::open(input);
        MT_CHECK(file);
        MT_CHECK(file->hasStream(u"sMaLl"));
        MT_CHECK(!file->hasStream(u"Missing"));
        const auto mini = file->read(u"SMALL", small.size());
        const auto regular = file->read(u"Large", large.size());
        const auto prefix = file->prefix(u"Large", size + 7);
        const auto empty = file->read(u"Empty", 0);
        MT_CHECK(mini && *mini == small);
        MT_CHECK(regular && *regular == large);
        MT_CHECK(prefix && *prefix == Bytes(large.begin(), large.begin() + size + 7));
        MT_CHECK(empty && empty->empty());
        hasError(file->read(u"Small", small.size() - 1), "error.documents.legacy_limit");
        hasError(file->read(u"Missing", 0), "error.documents.compound_stream");
    }
}

MT_TEST(legacy_compound_rejects_cycles_and_truncated_sectors) {
    const Folder folder;
    const auto input = folder / L"broken.ole";
    const auto fixture = Compound(512).make({{u"Small", pattern(100)}, {u"Large", pattern(4096)}});
    const auto fat = (std::size_t{word32(fixture, 76)} + 1) * 512;
    const auto miniFat = (std::size_t{word32(fixture, 60)} + 1) * 512;
    const auto start = word32(fixture, 512 + 2 * 128 + 116);
    const auto dir = word32(fixture, 48);
    const auto child = word32(fixture, 512 + 76);
    const std::array corruptions{
        std::pair{fat + 4 * start, start},
        std::pair{fat + 4 * dir, dir},
        std::pair{miniFat, 0u},
        std::pair{512u + std::size_t{child} * 128 + 72, child},
        std::pair{512u + std::size_t{child} * 128 + 116, 0xFFFFFFFDu}
    };
    for (const auto& [offset, value] : corruptions) {
        auto broken = fixture;
        put(broken, offset, value, 4);
        write(input, broken);
        hasError(compoundKind(input), "error.documents.compound_invalid");
    }
    auto shortFile = fixture;
    shortFile.pop_back();
    write(input, shortFile);
    hasError(compoundKind(input), "error.documents.compound_invalid");
}

MT_TEST(legacy_compound_kinds_protected_inputs_and_cancellation) {
    const Folder folder;
    const auto input = folder / L"any-extension.bin";
    const auto kindIs = [&](const Bytes& fixture, CompoundKind expected) {
        write(input, fixture);
        const auto kind = compoundKind(input);
        MT_CHECK(kind && *kind == expected);
    };
    Bytes word(32), current(24);
    put(word, 0, 0xA5EC, 2);
    put(current, 0, 20, 4);
    put(current, 4, 0xE391C05F, 4);
    kindIs(Compound(512).make({{u"WordDocument", word}}), CompoundKind::OldWord);
    kindIs(Compound(512).make({{u"PowerPoint Document", {}}, {u"Current User", record(0x0FF6, current)}}), CompoundKind::OldPowerPoint);
    kindIs(Compound(512).make({{u"Workbook", {}}}), CompoundKind::OldExcel);
    kindIs(Compound(512).make({{u"Book", {}}}), CompoundKind::OldExcel);
    kindIs(Compound(512).make({{u"Other", {}}}), CompoundKind::Other);
    kindIs(narrow("ordinary"), CompoundKind::Other);
    kindIs(Compound(4096).make({{u"EncryptionInfo", Bytes(8)}, {u"EncryptedPackage", Bytes(16)}}), CompoundKind::EncryptedPackage);
    hasError(readDoc(input), "error.documents.legacy_password");
    hasError(readPpt(input), "error.documents.legacy_password");
    put(word, 10, 0x0100, 2);
    write(input, Compound(512).make({{u"WordDocument", word}}));
    hasError(compoundKind(input), "error.documents.legacy_password");
    hasError(readDoc(input), "error.documents.legacy_password");
    put(current, 4, 0xF3D1C4DF, 4);
    write(input, Compound(512).make({{u"PowerPoint Document", {}}, {u"Current User", record(0x0FF6, current)}}));
    hasError(compoundKind(input), "error.documents.legacy_password");
    hasError(readPpt(input), "error.documents.legacy_password");
    std::stop_source stop;
    stop.request_stop();
    ReadOptions options;
    options.stop = stop.get_token();
    hasError(compoundKind(input, options.stop), mt::formats::cancelledKey);
    hasError(readDoc(input, options), mt::formats::cancelledKey);
    hasError(readPpt(input, options), mt::formats::cancelledKey);
}
